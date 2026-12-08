#include "PipelineManager.h"
#include "Fvog/detail/Hash2.h"
#include "Core/Assert2.h"

#include "tracy/Tracy.hpp"
#include "spdlog/spdlog.h"
#include "platform/choc_FileWatcher.h"

namespace
{
  PipelineManager* globalPipelineManagerInstance = nullptr;
}

PipelineManager::GraphicsPipelineKey::operator bool() const noexcept
{
  return id_ != 0;
}

Fvog::GraphicsPipeline& PipelineManager::GraphicsPipelineKey::GetPipeline() const
{
  ASSERT(pipelineManager_);
  auto& pipeline = pipelineManager_->graphicsPipelines_.at(id_).pipeline;
  ASSERT(pipeline);
  return *pipeline;
}

PipelineManager::ComputePipelineKey::operator bool() const noexcept
{
  return id_ != 0;
}

Fvog::ComputePipeline& PipelineManager::ComputePipelineKey::GetPipeline() const
{
  ASSERT(pipelineManager_);
  auto& pipeline = pipelineManager_->computePipelines_.at(id_).pipeline;
  ASSERT(pipeline);
  return *pipeline;
}

PipelineManager::PipelineManager()
{
  fileWatcher_ = std::jthread(
    [this](std::stop_token stopToken)
    {
      while (!stopToken.stop_requested())
      {
        using namespace std::chrono_literals;
        
        {
          ZoneScopedN("Lock and iterate shaders");
          auto lock = std::lock_guard(mutex_);
          for (auto& [_, shaderModule] : shaderModules_)
          {
            const auto lastWrite = std::filesystem::last_write_time(shaderModule->info.path);
            if (lastWrite > shaderModule->lastWriteTime)
            {
              shaderModule->isOutOfDate->store(true);
              shaderModule->lastWriteTime = lastWrite;
            }
          }
        }

        ZoneScopedN("Wait up to 200ms");
        auto fakeLock = std::unique_lock(exitMutex_);
        exitCondVar_.wait_for(fakeLock, 200ms);
      }
  });
}

PipelineManager::~PipelineManager()
{
  ZoneScoped;
  fileWatcher_.request_stop();
  exitCondVar_.notify_one();
  fileWatcher_.join();
}

PipelineManager::ComputePipelineKey PipelineManager::EnqueueCompileComputePipeline(const ComputePipelineCreateInfo& createInfo)
{
  auto& shaderModuleValue = EmplaceOrGetShaderModuleValue(createInfo.shaderModuleInfo);

  auto myId = nextId_++;
  computePipelines_.emplace(myId,
    ComputePipelineValue{
      .pipeline = std::make_unique<Fvog::ComputePipeline>(
        // TODO: defer pipeline creation
        Fvog::ComputePipelineInfo{.name = createInfo.name, .shader = shaderModuleValue.shader.get(), .useMinSubgroupSize = createInfo.useMinSubgroupSize}),
      .shaderModuleValue = &shaderModuleValue,
      .useMinSubgroupSize = createInfo.useMinSubgroupSize,
    });
  return ComputePipelineKey{myId, this};
}

PipelineManager::GraphicsPipelineKey PipelineManager::EnqueueCompileGraphicsPipeline(const GraphicsPipelineCreateInfo& createInfo)
{
  ShaderModuleValue* fragmentModule{};
  ShaderModuleValue* vertexModule{};

  auto stages = std::vector<ShaderModuleCreateInfo>();

  if (createInfo.fragmentModuleInfo)
  {
    fragmentModule = &EmplaceOrGetShaderModuleValue(*createInfo.fragmentModuleInfo);
    ASSERT(fragmentModule->status == Status::SUCCESS);
    stages.push_back(*createInfo.fragmentModuleInfo);
  }

  if (createInfo.vertexModuleInfo)
  {
    vertexModule = &EmplaceOrGetShaderModuleValue(*createInfo.vertexModuleInfo);
    ASSERT(vertexModule->status == Status::SUCCESS);
    stages.push_back(*createInfo.vertexModuleInfo);
  }

  auto myId = nextId_++;
  graphicsPipelines_.emplace(myId,
    GraphicsPipelineValue{
      .pipeline = std::make_unique<Fvog::GraphicsPipeline>(Fvog::GraphicsPipelineInfo{
        .name                = createInfo.name,
        .vertexShader        = vertexModule ? vertexModule->shader.get() : nullptr,
        .fragmentShader      = fragmentModule ? fragmentModule->shader.get() : nullptr,
        .inputAssemblyState  = createInfo.state.inputAssemblyState,
        .rasterizationState  = createInfo.state.rasterizationState,
        .multisampleState    = createInfo.state.multisampleState,
        .depthState          = createInfo.state.depthState,
        .stencilState        = createInfo.state.stencilState,
        .colorBlendState     = createInfo.state.colorBlendState,
        .renderTargetFormats = createInfo.state.renderTargetFormats,
        .fsUseMinSubgroupSize = createInfo.fsUseMinSubgroupSize,
      }),
      .stages   = std::move(stages),
      .state    = createInfo.state,
      .fsUseMinSubgroupSize = createInfo.fsUseMinSubgroupSize,
    });
  return GraphicsPipelineKey{myId, this};
}

void PipelineManager::EnqueueRecompileShader(const ShaderModuleCreateInfo& shaderInfo)
{
  ZoneScoped;

  try
  {
    auto& shaderModule = shaderModules_.at(shaderInfo);
    shaderModule->status = Status::PENDING;
    *shaderModule->isOutOfDate = false;
    //shaderModule->lastWriteTime = std::filesystem::directory_entry(shaderInfo.path).last_write_time();

    // TODO: defer, name (see below)

    try
    {
      auto newShader       = Fvog::Shader(shaderInfo.stage, shaderInfo.path);
      *shaderModule->shader = std::move(newShader);
      shaderModule->status  = Status::SUCCESS;
    }
    catch (std::exception&)
    {
      shaderModule->status = Status::FAILED;
      throw;
    }

    // Recompile all pipelines that use this shader
    for (auto& [_, v] : computePipelines_)
    {
      if (v.shaderModuleValue == shaderModule.get())
      {
        try
        {
          auto newPipeline = Fvog::ComputePipeline({
            .name   = "temp", // TODO: reuse actual pipeline name
            .shader = shaderModule->shader.get(),
            .useMinSubgroupSize = v.useMinSubgroupSize,
          });

          *v.pipeline = std::move(newPipeline);
        }
        catch (std::exception& e)
        {
          // TODO: invoke pipeline completion handler or something
          spdlog::error("Failed to compile compute pipeline. Reason: {}", e.what());
        }
      }
    }

    for (auto& [_, v] : graphicsPipelines_)
    {
      if (std::find(v.stages.begin(), v.stages.end(), shaderModule->info) != v.stages.end())
      {
        try
        {
          Fvog::Shader* vs{};
          Fvog::Shader* fs{};
          for (const auto& stage : v.stages)
          {
            switch (stage.stage)
            {
            case Fvog::PipelineStage::VERTEX_SHADER: vs = shaderModules_.at(stage)->shader.get(); break;
            case Fvog::PipelineStage::FRAGMENT_SHADER: fs = shaderModules_.at(stage)->shader.get(); break;
            default: PANIC;
            }
          }

          auto newPipeline = Fvog::GraphicsPipeline({
            .name                = std::string(v.pipeline->Name()),
            .vertexShader        = vs,
            .fragmentShader      = fs,
            .inputAssemblyState  = v.state.inputAssemblyState,
            .rasterizationState  = v.state.rasterizationState,
            .multisampleState    = v.state.multisampleState,
            .depthState          = v.state.depthState,
            .stencilState        = v.state.stencilState,
            .colorBlendState     = v.state.colorBlendState,
            .renderTargetFormats = v.state.renderTargetFormats,
            .fsUseMinSubgroupSize = v.fsUseMinSubgroupSize,
          });

          *v.pipeline = std::move(newPipeline);
        }
        catch (std::exception& e)
        {
          // TODO: invoke pipeline completion handler or something
          spdlog::error("Failed to recompile graphics pipeline {}:\n{}", v.pipeline->Name(), e.what());
        }
      }
    }
  }
  catch(std::exception& e)
  {
    // TODO: invoke shader completion handler or something
    spdlog::error("Failed to recompile shader {}:\n{}", shaderInfo.path.string(), e.what());
  }
}

void PipelineManager::EnqueueModifiedShaders()
{
  ZoneScoped;

  for (auto& [_, shaderModule] : shaderModules_)
  {
    if (*shaderModule->isOutOfDate)
    {
      EnqueueRecompileShader(shaderModule->info);
    }
  }
}

std::vector<const PipelineManager::ShaderModuleValue*> PipelineManager::GetShaderModules() const
{
  ZoneScoped;

  auto modules = std::vector<const ShaderModuleValue*>();
  modules.reserve(shaderModules_.size());

  for (auto& [_, value] : shaderModules_)
  {
    modules.push_back(value.get());
  }

  return modules;
}

std::vector<Fvog::GraphicsPipeline*> PipelineManager::GetGraphicsPipelines() const
{
  ZoneScoped;

  auto pipelines = std::vector<Fvog::GraphicsPipeline*>();
  pipelines.reserve(graphicsPipelines_.size());

  for (auto& [_, pipelineInfo] : graphicsPipelines_)
  {
    pipelines.push_back(pipelineInfo.pipeline.get());
  }

  return pipelines;
}

std::vector<Fvog::ComputePipeline*> PipelineManager::GetComputePipelines() const
{
  ZoneScoped;

  auto pipelines = std::vector<Fvog::ComputePipeline*>();
  pipelines.reserve(computePipelines_.size());

  for (auto& [_, pipelineInfo] : computePipelines_)
  {
    pipelines.push_back(pipelineInfo.pipeline.get());
  }

  return pipelines;
}

PipelineManager::ShaderModuleValue& PipelineManager::EmplaceOrGetShaderModuleValue(const ShaderModuleCreateInfo& createInfo)
{
  ZoneScoped;

  // TODO: defer shader creation
  if (auto it = shaderModules_.find(createInfo); it != shaderModules_.end())
  {
    return *it->second;
  }

  auto shaderModule = std::make_unique<ShaderModuleValue>();
  *shaderModule = ShaderModuleValue{
    .info = createInfo,
    // TODO: defer shader creation
    // TODO: pass name to shader (derive from path?)
  };
  try
  {
    shaderModule->shader = std::make_unique<Fvog::Shader>(createInfo.stage, createInfo.path);
    shaderModule->lastWriteTime = std::filesystem::last_write_time(createInfo.path);
    shaderModule->status = Status::SUCCESS;
  }
  catch (std::exception& e)
  {
    spdlog::error("Error compiling shader {}:\n{}", createInfo.path.string(), e.what());
    shaderModule->status = Status::FAILED;
  }

  auto lock = std::lock_guard(mutex_);
  return *shaderModules_.emplace(createInfo, std::move(shaderModule)).first->second;
}

std::size_t PipelineManager::HashShaderModuleCreateInfo::operator()(const ShaderModuleCreateInfo& s) const noexcept
{
  auto hashed = std::make_tuple(s.stage, s.path);

  return Fvog::detail::hashing::hash<decltype(hashed)>{}(hashed);
}

void CreateGlobalPipelineManager()
{
  globalPipelineManagerInstance = new PipelineManager();
}

PipelineManager& GetPipelineManager()
{
  return *globalPipelineManagerInstance;
}

void DestroyGlobalPipelineManager()
{
  delete globalPipelineManagerInstance;
}
