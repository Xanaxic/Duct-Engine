#include "engine/core/identity/asset_id.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/serialization/binary_writer.h"

#include <cassert>
#include <cstddef>
#include <initializer_list>
#include <vector>

using namespace duct;

namespace {

auto FloatEq(float a, float b) -> bool {
    return math::NearlyEqual(a, b, 0.0001F, 0.0001F);
}

auto MakeBytes(std::initializer_list<unsigned char> vals) -> std::vector<std::byte> {
    std::vector<std::byte> result;
    for (auto v : vals) {
        result.push_back(static_cast<std::byte>(v));
    }
    return result;
}

} // namespace

static void TestSaveLoadEmptyScene() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    // Load into fresh world
    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    auto loadResult = serializer.Load(sceneWorld2, data);
    assert(loadResult.IsOk());
}

static void TestSaveLoadOneEntity() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity();
    auto& t = world.GetComponent<scene::Transform>(e).Unwrap().get();
    t.position = math::float3{1.0F, 2.0F, 3.0F};

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    assert(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const scene::Transform>(
        [&](ecs::EntityHandle /*entity*/, const scene::Transform& loaded) {
            ++found;
            assert(FloatEq(loaded.position.x, 1.0F));
            assert(FloatEq(loaded.position.y, 2.0F));
            assert(FloatEq(loaded.position.z, 3.0F));
        });
    assert(found == 1);
}

static void TestSaveLoadNamedEntity() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity();
    assert(sceneWorld.SetName(e, "TestEntity").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    assert(serializer.Load(sceneWorld2, data).IsOk());

    auto names = sceneWorld2.FindByName("TestEntity");
    assert(names.size() == 1);
}

static void TestSaveLoadParentChild() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();
    assert(sceneWorld.SetName(parent, "Parent").IsOk());
    assert(sceneWorld.SetName(child, "Child").IsOk());
    assert(sceneWorld.SetParent(child, parent).IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    assert(serializer.Load(sceneWorld2, data).IsOk());

    // Verify parent-child relationship survives save/load
    auto loadedParents = sceneWorld2.FindByName("Parent");
    assert(loadedParents.size() == 1);
    auto loadedChildren = sceneWorld2.FindByName("Child");
    assert(loadedChildren.size() == 1);

    auto loadedParent = loadedParents[0];
    auto loadedChild = loadedChildren[0];

    auto gotParent = sceneWorld2.GetParent(loadedChild);
    assert(gotParent.has_value());
    assert(gotParent.value() == loadedParent);

    auto children = sceneWorld2.GetChildren(loadedParent);
    assert(children.size() == 1);
    assert(children[0] == loadedChild);
}

static void TestSaveLoadTag() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity();
    assert(sceneWorld.SetTag(e, "MainCamera").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    assert(serializer.Load(sceneWorld2, data).IsOk());

    auto found = sceneWorld2.FindByTag("MainCamera");
    assert(found.has_value());
}

static void TestBadMagicReturnsError() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto data = MakeBytes({0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00});

    auto result = serializer.Load(sceneWorld, data);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

static void TestNewerVersionReturnsError() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto data = MakeBytes({0x53, 0x43, 0x4E, 0x30, // SCN0
                           0xFF, 0xFF, 0xFF, 0xFF, // version too new
                           0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});

    auto result = serializer.Load(sceneWorld, data);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::SchemaVersionMismatch);
}

static void TestTruncatedHeaderReturnsError() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto data = MakeBytes({0x53, 0x43}); // Only 2 bytes
    auto result = serializer.Load(sceneWorld, data);
    assert(result.IsErr());
}

static void TestLoadIntoNonEmptyWorldReturnsError() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    // Add an entity first
    (void)sceneWorld.CreateEntity();

    // Even with a minimal valid save buffer, should fail because world is non-empty
    auto data = MakeBytes({0x53, 0x43, 0x4E, 0x30, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00});
    auto result = serializer.Load(sceneWorld, data);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

static void TestFailedLoadLeavesWorldEmpty() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    (void)sceneWorld.CreateEntity();
    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();
    data.pop_back(); // Remove metadata flags after a valid transform section.

    ecs::World loadWorld;
    scene::SceneWorld loadSceneWorld(loadWorld);
    auto result = serializer.Load(loadSceneWorld, data);
    assert(result.IsErr());
    assert(loadWorld.GetEntityCount() == 0);
    assert(loadSceneWorld.GetSceneEntityCount() == 0);
}

static void TestSaveLoadMeshRendererRoundtrip() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity();
    auto addResult = world.AddComponent<scene::MeshRenderer>(e);
    assert(addResult.IsOk());
    auto& mr = addResult.Unwrap().get();
    mr.meshRef.assetId = core::AssetId{100, 200};
    mr.materialRef.assetId = core::AssetId{300, 400};
    mr.visible = false;

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    assert(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const scene::MeshRenderer>(
        [&](ecs::EntityHandle, const scene::MeshRenderer& loaded) {
            ++found;
            assert((loaded.meshRef.assetId == core::AssetId{100, 200}));
            assert((loaded.materialRef.assetId == core::AssetId{300, 400}));
            assert(loaded.visible == false);
            assert(loaded.meshRef.GetCachedHandle().IsNull());
        });
    assert(found == 1);
}

static void TestSaveLoadMixedMeshRendererPresence() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e1 = sceneWorld.CreateEntity();
    assert(sceneWorld.SetName(e1, "WithMR").IsOk());
    auto addResult = world.AddComponent<scene::MeshRenderer>(e1);
    assert(addResult.IsOk());
    addResult.Unwrap().get().meshRef.assetId = core::AssetId{7, 7};

    auto e2 = sceneWorld.CreateEntity();
    assert(sceneWorld.SetName(e2, "WithoutMR").IsOk());
    // No MeshRenderer

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    assert(serializer.Load(sceneWorld2, data).IsOk());

    auto with = sceneWorld2.FindByName("WithMR");
    assert(with.size() == 1);
    auto* mr = world2.TryGetComponent<scene::MeshRenderer>(with[0]);
    assert(mr != nullptr);
    assert((mr->meshRef.assetId == core::AssetId{7, 7}));

    auto without = sceneWorld2.FindByName("WithoutMR");
    assert(without.size() == 1);
    auto* noMR = world2.TryGetComponent<scene::MeshRenderer>(without[0]);
    assert(noMR == nullptr);
}

static void TestSaveLoadDirectionalLightRoundtrip() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity();
    auto addResult = world.AddComponent<scene::DirectionalLight>(e);
    assert(addResult.IsOk());
    auto& light = addResult.Unwrap().get();
    light.directionTowardLight = math::float3{0.0F, -1.0F, 0.25F};
    light.color = math::float3{0.7F, 0.8F, 1.0F};
    light.intensity = 2.5F;
    light.ambientStrength = 0.05F;

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    assert(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const scene::DirectionalLight>(
        [&](ecs::EntityHandle, const scene::DirectionalLight& loaded) {
            ++found;
            assert(math::NearlyEqual(loaded.directionTowardLight, light.directionTowardLight));
            assert(math::NearlyEqual(loaded.color, light.color));
            assert(FloatEq(loaded.intensity, light.intensity));
            assert(FloatEq(loaded.ambientStrength, light.ambientStrength));
        });
    assert(found == 1);
}

static void TestSaveLoadMixedDirectionalLightPresence() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e1 = sceneWorld.CreateEntity();
    assert(sceneWorld.SetName(e1, "WithLight").IsOk());
    auto addResult = world.AddComponent<scene::DirectionalLight>(e1);
    assert(addResult.IsOk());
    addResult.Unwrap().get().intensity = 4.0F;

    auto e2 = sceneWorld.CreateEntity();
    assert(sceneWorld.SetName(e2, "WithoutLight").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    assert(serializer.Load(sceneWorld2, data).IsOk());

    auto with = sceneWorld2.FindByName("WithLight");
    assert(with.size() == 1);
    auto* loadedLight = world2.TryGetComponent<scene::DirectionalLight>(with[0]);
    assert(loadedLight != nullptr);
    assert(FloatEq(loadedLight->intensity, 4.0F));

    auto without = sceneWorld2.FindByName("WithoutLight");
    assert(without.size() == 1);
    auto* noLight = world2.TryGetComponent<scene::DirectionalLight>(without[0]);
    assert(noLight == nullptr);
}

static void TestV1FileLoadsWithoutMeshRenderer() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    // Register Transform reflection so BinaryWriter can serialize properly.
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(scene::Transform::RegisterReflection(refReg).IsOk());

    // Produce a valid BinaryWriter blob for an empty transform section.
    serial::BinaryWriter transformWriter(typeRegistry);
    transformWriter.BeginDocument();
    auto transformData = transformWriter.EndDocument();

    // Craft a v1 file: header + valid transform blob, no MeshRenderer section.
    std::vector<std::byte> data;
    auto pushU32 = [&](std::uint32_t v) {
        data.push_back(static_cast<std::byte>(v & 0xFF));
        data.push_back(static_cast<std::byte>((v >> 8) & 0xFF));
        data.push_back(static_cast<std::byte>((v >> 16) & 0xFF));
        data.push_back(static_cast<std::byte>((v >> 24) & 0xFF));
    };
    pushU32(0x304E4353);                                       // magic "SCN0"
    pushU32(1);                                                // version = 1
    pushU32(0);                                                // entityCount = 0
    pushU32(static_cast<std::uint32_t>(transformData.size())); // transformSectionSize
    data.insert(data.end(), transformData.begin(), transformData.end());

    assert(serializer.Load(sceneWorld, data).IsOk());
}

static void TestV2FileLoadsWithoutDirectionalLight() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity();
    auto addResult = world.AddComponent<scene::MeshRenderer>(e);
    assert(addResult.IsOk());
    addResult.Unwrap().get().meshRef.assetId = core::AssetId{11, 22};

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();
    assert(data.size() >= 8);
    data[4] = static_cast<std::byte>(2);
    data[5] = static_cast<std::byte>(0);
    data[6] = static_cast<std::byte>(0);
    data[7] = static_cast<std::byte>(0);

    std::size_t offset = 8; // after magic + version
    auto readU32 = [&](std::size_t at) -> std::uint32_t {
        return static_cast<std::uint32_t>(data[at]) |
               (static_cast<std::uint32_t>(data[at + 1]) << 8) |
               (static_cast<std::uint32_t>(data[at + 2]) << 16) |
               (static_cast<std::uint32_t>(data[at + 3]) << 24);
    };

    const std::uint32_t entityCount = readU32(offset);
    offset += sizeof(std::uint32_t);
    const std::uint32_t transformSize = readU32(offset);
    offset += sizeof(std::uint32_t) + transformSize;
    const std::uint32_t meshSize = readU32(offset);
    offset += sizeof(std::uint32_t) + meshSize;
    const std::uint32_t lightSize = readU32(offset);
    offset += sizeof(std::uint32_t) + lightSize;
    (void)entityCount;
    data.erase(data.begin() + static_cast<std::ptrdiff_t>(offset - lightSize - sizeof(std::uint32_t)),
               data.begin() + static_cast<std::ptrdiff_t>(offset));

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    assert(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t lightCount = 0;
    world2.ForEachEntityWith<const scene::DirectionalLight>(
        [&](ecs::EntityHandle, const scene::DirectionalLight&) { ++lightCount; });
    assert(lightCount == 0);
}

static void TestCorruptedMeshSectionCleansUp() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity();
    auto addResult = world.AddComponent<scene::MeshRenderer>(e);
    assert(addResult.IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    // Truncate the data so the mesh section is incomplete
    data.resize(data.size() - 10); // remove some bytes from the end

    ecs::World loadWorld;
    scene::SceneWorld loadSceneWorld(loadWorld);
    auto result = serializer.Load(loadSceneWorld, data);
    assert(result.IsErr());
    assert(loadWorld.GetEntityCount() == 0); // cleanup worked
    assert(loadSceneWorld.GetSceneEntityCount() == 0);
}

static void TestCorruptedDirectionalLightSectionReturnsError() {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity();
    auto addResult = world.AddComponent<scene::DirectionalLight>(e);
    assert(addResult.IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();
    data.resize(data.size() - 8);

    ecs::World loadWorld;
    scene::SceneWorld loadSceneWorld(loadWorld);
    auto result = serializer.Load(loadSceneWorld, data);
    assert(result.IsErr());
    assert(loadWorld.GetEntityCount() == 0);
    assert(loadSceneWorld.GetSceneEntityCount() == 0);
}

int main() {
    TestSaveLoadEmptyScene();
    TestSaveLoadOneEntity();
    TestSaveLoadNamedEntity();
    TestSaveLoadParentChild();
    TestSaveLoadTag();
    TestBadMagicReturnsError();
    TestNewerVersionReturnsError();
    TestTruncatedHeaderReturnsError();
    TestLoadIntoNonEmptyWorldReturnsError();
    TestFailedLoadLeavesWorldEmpty();
    TestSaveLoadMeshRendererRoundtrip();
    TestSaveLoadMixedMeshRendererPresence();
    TestSaveLoadDirectionalLightRoundtrip();
    TestSaveLoadMixedDirectionalLightPresence();
    TestV1FileLoadsWithoutMeshRenderer();
    TestV2FileLoadsWithoutDirectionalLight();
    TestCorruptedMeshSectionCleansUp();
    TestCorruptedDirectionalLightSectionReturnsError();

    return 0;
}
