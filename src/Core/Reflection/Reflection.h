#pragma once
#include "entt/fwd.hpp"

#include <cstdint>
#include <unordered_map>
#include <optional>

class World;
class Scripting;

namespace Core::Reflection
{
  enum Traits : uint16_t
  {
    // The component or member will not be serialized.
    // When loaded or replicated on the network, it will be initialized with its default value.
    TRANSIENT = 1 << 0,

    // The component or member will be completely excluded from the editor.
    NO_EDITOR = 1 << 1,

    // The component or member will appear in the editor, but cannot be modified.
    // Component with this trait cannot be directly added from the "Add Component" dropdown.
    EDITOR_READ_ONLY = 1 << 2,

    // The type is a variant and has registered the following functions (see the VARIANT_FUNCS macro in Reflection.cpp):
    // "type_hash"_hs: returns the hash (with entt::type_id<T>().hash()) of its currently held type.
    // "const_value"_hs: returns a const ref to the currently held value.
    // "value"_hs: returns a ref to the currently held value.
    VARIANT = 1 << 3,

    // Indicates top-level component types. Components appear in the editor and serve
    // as the root for serialization (saving, loading, and network replication).
    COMPONENT = 1 << 4,

    // The component will be replicated to clients on the network.
    REPLICATED = 1 << 5,

    // The type can be trivially copied (e.g. by memcpy) instead of member-wise copied for binary serialization.
    // Takes precedence over specific serialize functions.
    TRIVIAL = 1 << 6,

    // The type is a base class and owning pointers to it (via std::unique_ptr) will be serialized using the concrete type.
    // An ID will be serialized along with the concrete type.
    POLYMORPHIC = 1 << 7,

    // Automatically set on components for which std::is_empty_v<T> is true.
    EMPTY = 1 << 8,

    // Indicates top-level component types for items only. They are still considered for serialization
    // and will appear in the component menu for the item editor, but will not appear in the component
    // menu for game entities.
    ITEM_COMPONENT = 1 << 9,

    // Top-level component types for blocks only.
    BLOCK_COMPONENT = 1 << 10,

    // For std::optional, std::unique_ptr, and similar. Provides functions for has_value, emplace, and reset.
    OPTIONAL = 1 << 11,

    // Stronger version of TRIVIAL that also includes a promise to never change the layout of the type (without a revision).
    // This is akin to [[static]] in ImHex Pattern Language.
    // Allows data to use memcpy path in game saves.
    TRIVIAL_STATIC = TRIVIAL | (1 << 12),
  };

  constexpr Traits operator|(Traits a, Traits b)
  {
    return static_cast<Traits>((uint32_t)a | (uint32_t)b);
  }

  // https://dev.epicgames.com/documentation/en-us/unreal-engine/remote-procedure-calls-in-unreal-engine#matrixofrpcexecution
  enum class RpcTraits
  {
    // Executes on clients or the server if there's no applicable client connection.
    Client = 1 << 0,

    // Executes on the server only.
    Server = 1 << 1,

    // Executes on the remote side of the connection only.
    Remote = 1 << 2,

    // Executes on all clients and the server. If called by a client, only executes on that client.
    Broadcast = 1 << 3,

    // Low latency, but RPC may be dropped. RPCs are otherwise reliable.
    Unreliable = 1 << 4,

    // Intended for RPCs that interact with the voxel world. These go on another channel to not block other gameplay events.
    UseVoxelChannel = 1 << 5,
  };

  constexpr RpcTraits operator|(RpcTraits a, RpcTraits b)
  {
    return static_cast<RpcTraits>((uint32_t)a | (uint32_t)b);
  }

  constexpr RpcTraits operator&(RpcTraits a, RpcTraits b)
  {
    return static_cast<RpcTraits>((uint32_t)a & (uint32_t)b);
  }

  struct HsHasher
  {
    size_t operator()(const entt::hashed_string& hs) const noexcept;
  };
  using PropertiesMap = std::unordered_map<entt::hashed_string, entt::meta_any, HsHasher>;
  
  const char* EnumToString(entt::meta_any value);
  std::optional<entt::meta_any> RawNameToEnum(entt::meta_type type, const char* string);

  // Like EnumToString, except returns the "name" property, even if "display_name" exists.
  const char* EnumToRawName(entt::meta_any value);

  const char* EnumToIcon(entt::meta_any value);

  void Initialize(Scripting& scripting);
  void Cleanup();
}
