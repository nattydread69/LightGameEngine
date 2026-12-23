// SPDX-License-Identifier: LGPL-3.0-or-later
//
// Light Game Engine
// Copyright (C) 2026 and onwards Dr. Nathanael John Inkson
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Lesser General Public License as published
// by the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

#include "TestHarness.h"

#include "LightGameEngine/Backends/NullRenderer.h"
#include "LightGameEngine/Rendering/RenderResourceCache.h"
#include "LightGameEngine/Scene/GameWorld.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

using namespace lge;
using namespace lge::test;

namespace
{

MeshData triangle()
{
	MeshData data;
	data.vertices = {MeshVertex {{0.0f, 0.0f, 0.0f}}, MeshVertex {{1.0f, 0.0f, 0.0f}}, MeshVertex {{0.0f, 1.0f, 0.0f}}};
	data.indices = {0, 1, 2};
	return data;
}

TestCase const nullRendererLifecycle {"NullRenderer: initialises without any graphics device", []
	{
		NullRenderer renderer;
		RenderStatistics const stats = renderer.statistics();
		checkEqual(stats.framesRendered, std::uint64_t {0}, "no frames yet");
		renderer.resize(800, 600);
		checkEqual(renderer.width(), 800u, "width");
		checkEqual(renderer.height(), 600u, "height");
		renderer.render(RenderScene {});
		checkEqual(renderer.statistics().framesRendered, std::uint64_t {1}, "empty frame rendered");
	}};

TestCase const blendedMeshMaterial {"NullRenderer: custom mesh blending is opt-in and retained", []
	{
		NullRenderer renderer;
		MaterialDescription description;
		check(!description.customMeshAlphaBlending, "custom meshes default to opaque");
		description.customMeshAlphaBlending = true;
		auto const handle = renderer.createMaterial(description);
		check(renderer.material(handle)->customMeshAlphaBlending, "blend setting is retained");
	}};

TestCase const resourceHandles {"NullRenderer: resource handles are generation-checked", []
	{
		NullRenderer renderer;
		MeshHandle const cube = renderer.createMesh(MeshDescription::primitive(PrimitiveShape::Cube));
		MeshHandle const custom = renderer.createMesh(MeshDescription::custom(triangle(), "triangle"));
		MaterialHandle const red = renderer.createMaterial(MaterialDescription {{1.0f, 0.0f, 0.0f, 1.0f}});
		check(cube.isValid() && custom.isValid() && red.isValid(), "valid handles");
		checkEqual(renderer.statistics().meshes, std::size_t {2}, "two meshes");
		renderer.destroyMesh(cube);
		check(renderer.mesh(cube) == nullptr, "destroyed mesh is gone");
		checkThrows<std::invalid_argument>([&]
			{
				renderer.destroyMesh(cube);
			}, "double destroy throws");
		MeshHandle const reused = renderer.createMesh(MeshDescription::primitive(PrimitiveShape::Sphere));
		checkEqual(reused.index, cube.index, "slot reused");
		check(reused != cube, "but the handle differs");
		check(renderer.mesh(cube) == nullptr, "stale handle still rejected");
	}};

TestCase const invalidMeshRejected {"NullRenderer: invalid mesh data is rejected", []
	{
		NullRenderer renderer;
		MeshData bad = triangle();
		bad.indices = {0, 1, 7};
		checkThrows<std::invalid_argument>([&]
			{
				(void)renderer.createMesh(MeshDescription::custom(bad));
			}, "index out of range");
		bad.indices = {0, 1};
		checkThrows<std::invalid_argument>([&]
			{
				(void)renderer.createMesh(MeshDescription::custom(bad));
			}, "incomplete triangle");
		checkThrows<std::invalid_argument>([&]
			{
				(void)renderer.createMesh(MeshDescription::custom(MeshData {}));
			}, "empty");
	}};

TestCase const sceneSubmission {"NullRenderer: counts submitted, drawn and rejected objects", []
	{
		NullRenderer renderer;
		GameWorld world;
		MeshHandle const mesh = renderer.createMesh(MeshDescription::primitive(PrimitiveShape::Cube));
		MaterialHandle const material = renderer.createMaterial(MaterialDescription {});
		for (int i = 0; i < 3; ++i)
		{
			Entity const e = world.createEntity();
			world.add<MeshRendererComponent>(e, MeshRendererComponent {mesh, material, true});
		}
		Entity const broken = world.createEntity();
		world.add<MeshRendererComponent>(broken, MeshRendererComponent {MeshHandle {}, material, true});
		world.add<LightComponent>(world.createEntity());

		RenderScene scene;
		world.extractRenderScene(scene, 1.0);
		scene.texts.push_back(ScreenText {1, "Score: 0"});
		renderer.render(scene);
		RenderStatistics const stats = renderer.statistics();
		checkEqual(stats.submittedObjects, std::size_t {4}, "submitted");
		checkEqual(stats.drawnObjects, std::size_t {3}, "drawn");
		checkEqual(stats.rejectedObjects, std::size_t {1}, "invalid handle rejected, not fatal");
		checkEqual(stats.lights, std::size_t {1}, "lights");
		checkEqual(stats.texts, std::size_t {1}, "texts");

		renderer.destroyMaterial(material);
		renderer.render(scene);
		checkEqual(renderer.statistics().drawnObjects, std::size_t {0}, "destroyed material invalidates objects safely");
	}};

TestCase const planePrimitive {"PrimitiveShape::Plane: unit square facing +Y, cached and drawn", []
	{
		MeshData const plane = unitPlaneMesh();
		validateMeshData(plane);
		checkEqual(plane.vertices.size(), std::size_t {4}, "four vertices");
		checkEqual(plane.indices.size(), std::size_t {6}, "two triangles");
		for (MeshVertex const& v : plane.vertices)
		{
			check(v.position.y == 0.0f && std::abs(v.position.x) == 0.5f && std::abs(v.position.z) == 0.5f, "corner of the unit square");
			check(v.normal == glm::vec3 (0.0f, 1.0f, 0.0f), "normal is +Y");
		}
		for (std::size_t t = 0; t < 2; ++t)
		{
			glm::vec3 const a = plane.vertices[plane.indices[t * 3]].position;
			glm::vec3 const b = plane.vertices[plane.indices[t * 3 + 1]].position;
			glm::vec3 const c = plane.vertices[plane.indices[t * 3 + 2]].position;
			check(glm::cross(b - a, c - a).y > 0.0f, "counter-clockwise seen from +Y");
		}
		NullRenderer renderer;
		RenderResourceCache cache {renderer};
		check(cache.primitive(PrimitiveShape::Plane) == cache.primitive(PrimitiveShape::Plane), "same handle for the plane");
		check(!(cache.primitive(PrimitiveShape::Plane) == cache.primitive(PrimitiveShape::Hex)), "hex and plane have their own keys");
	}};

TestCase const resourceCache {"RenderResourceCache: creates each resource once and releases on destruction", []
	{
		NullRenderer renderer;
		{
			RenderResourceCache cache {renderer};
			MeshHandle const a = cache.primitive(PrimitiveShape::Cube);
			MeshHandle const b = cache.primitive(PrimitiveShape::Cube);
			check(a == b, "same handle for same key");
			int created = 0;
			auto const factory = [&created]()
			{
				++created;
				return MeshDescription::custom(triangle());
			};
			(void)cache.mesh("meshes/triangle", factory);
			(void)cache.mesh("meshes/triangle", factory);
			checkEqual(created, 1, "factory runs once");
			MaterialHandle const m1 = cache.material("materials/red", MaterialDescription {{1, 0, 0, 1}});
			MaterialHandle const m2 = cache.material("materials/red", MaterialDescription {{0, 1, 0, 1}});
			check(m1 == m2, "material cached by key");
			checkEqual(renderer.statistics().meshes, std::size_t {2}, "two meshes in renderer");
			cache.releaseMesh("meshes/triangle");
			check(!cache.containsMesh("meshes/triangle"), "released");
			checkEqual(renderer.statistics().meshes, std::size_t {1}, "renderer resource destroyed");
		}
		checkEqual(renderer.statistics().meshes, std::size_t {0}, "cache destructor releases meshes");
		checkEqual(renderer.statistics().materials, std::size_t {0}, "and materials");
	}};

TestCase const perspectiveProjection {"RenderCamera: perspective matrix", []
	{
		RenderCamera camera;
		camera.verticalFieldOfViewDegrees = 90.0;
		glm::dmat4 const projection = camera.projectionMatrix(1.0);
		checkNear(projection[1][1], 1.0, 1e-12, "cot(45 deg) = 1");
		glm::dvec4 const clip = projection * camera.viewMatrix() * glm::dvec4 {0.0, 0.0, -10.0, 1.0};
		check(clip.w > 0.0, "point in front of the camera");
	}};

TextureDescription checkerboard(std::uint32_t const size)
{
	TextureDescription description;
	description.width = size;
	description.height = size;
	description.name = "checker";
	for (std::uint32_t y = 0; y < size; ++y)
	{
		for (std::uint32_t x = 0; x < size; ++x)
		{
			std::uint8_t const value = ((x + y) % 2 == 0) ? 255 : 40;
			description.rgba8.insert(description.rgba8.end(), {value, value, value, 255});
		}
	}
	return description;
}

TestCase const textureLifecycle {"NullRenderer: textures are validated and generation-checked", []
	{
		NullRenderer renderer;
		TextureHandle const texture = renderer.createTexture(checkerboard(4));
		check(texture.isValid(), "valid texture handle");
		checkEqual(renderer.statistics().textures, std::size_t {1}, "one texture");
		renderer.destroyTexture(texture);
		check(renderer.texture(texture) == nullptr, "destroyed texture is gone");
		checkThrows<std::invalid_argument>([&]
			{
				renderer.destroyTexture(texture);
			}, "double destroy throws");

		TextureDescription wrongSize = checkerboard(4);
		wrongSize.rgba8.pop_back();
		checkThrows<std::invalid_argument>([&]
			{
				(void)renderer.createTexture(wrongSize);
			}, "pixel data of the wrong length is rejected");
		checkThrows<std::invalid_argument>([&]
			{
				(void)renderer.createTexture(TextureDescription {});
			}, "an empty description is rejected");
		TextureDescription both = checkerboard(2);
		both.path = "x.png";
		checkThrows<std::invalid_argument>([&]
			{
				(void)renderer.createTexture(both);
			}, "path and pixels together are rejected");
	}};

TestCase const spritesAreCountedAndStaleOnesRejected {"NullRenderer: sprites need a live texture", []
	{
		NullRenderer renderer;
		TextureHandle const live = renderer.createTexture(checkerboard(4));
		TextureHandle const doomed = renderer.createTexture(checkerboard(2));
		renderer.destroyTexture(doomed);
		RenderScene scene;
		RenderSprite good;
		good.id = 1;
		good.texture = live;
		RenderSprite stale;
		stale.id = 2;
		stale.texture = doomed;
		scene.sprites = {good, stale};
		renderer.render(scene);
		RenderStatistics const stats = renderer.statistics();
		checkEqual(stats.submittedSprites, std::size_t {2}, "both submitted");
		checkEqual(stats.drawnSprites, std::size_t {1}, "one drawn");
		checkEqual(stats.rejectedSprites, std::size_t {1}, "the stale one is skipped, not an error");
		scene.clear();
		check(scene.sprites.empty(), "clear empties the sprite list");
	}};

TestCase const customMeshTextureLifecycle {"Custom mesh UVs and texture handles are validated", []
	{
		NullRenderer renderer;
		MeshData data = triangle();
		data.uvs = {{0, 0}, {1, 0}};
		checkThrows<std::invalid_argument>([&] { (void)renderer.createMesh(MeshDescription::custom(data)); }, "incomplete UV array rejected");
		data.uvs.push_back({0, 1});
		auto const mesh = renderer.createMesh(MeshDescription::custom(data));
		TextureDescription encoded;
		encoded.encoded = {1, 2, 3};
		auto const texture = renderer.createTexture(encoded);
		MaterialDescription material;
		material.customMeshTexture = texture;
		auto const handle = renderer.createMaterial(material);
		RenderObject object;
		object.mesh = mesh;
		object.material = handle;
		RenderScene scene;
		scene.objects.push_back(object);
		renderer.render(scene);
		checkEqual(renderer.statistics().drawnObjects, std::size_t {1}, "textured mesh drawn");
		renderer.destroyTexture(texture);
		renderer.render(scene);
		checkEqual(renderer.statistics().rejectedObjects, std::size_t {1}, "stale texture rejects mesh");
		encoded.path = "also.png";
		checkThrows<std::invalid_argument>([&] { (void)renderer.createTexture(encoded); }, "multiple image sources rejected");
	}};

TestCase const atlasFrames {"atlasFrame: sheet cells in reading order, wrapping", []
	{
		glm::vec4 const first = atlasFrame(4, 2, 0);
		checkNear(first.x, 0.0, 1e-6, "frame 0 starts at the left");
		checkNear(first.z, 0.25, 1e-6, "a quarter wide");
		checkNear(first.w, 0.5, 1e-6, "half tall");
		glm::vec4 const second_row = atlasFrame(4, 2, 5);
		checkNear(second_row.x, 0.25, 1e-6, "frame 5 is column 1");
		checkNear(second_row.y, 0.5, 1e-6, "on the second row");
		check(atlasFrame(4, 2, 8) == atlasFrame(4, 2, 0), "the index wraps");
		checkThrows<std::invalid_argument>([]
			{
				(void)atlasFrame(0, 2, 0);
			}, "zero columns is rejected");
	}};

TestCase const spriteOrientation {"computeSpriteTransform: billboard, ground and pivot", []
	{
		RenderCamera camera;
		camera.orientation = glm::angleAxis(0.7, glm::dvec3 {0.0, 1.0, 0.0});
		RenderSprite sprite;
		sprite.position = {2.0, 1.0, 3.0};
		sprite.size = {2.0f, 4.0f};

		sprite.orientation = SpriteOrientation::Billboard;
		SpriteTransform const board = computeSpriteTransform(sprite, camera);
		glm::dvec3 const facing = board.rotation * glm::dvec3 {0.0, 0.0, 1.0};
		glm::dvec3 const towardsCamera = camera.orientation * glm::dvec3 {0.0, 0.0, 1.0};
		checkNear(glm::dot(facing, towardsCamera), 1.0, 1e-9, "a billboard faces the camera");
		checkNear(board.center.x, 2.0, 1e-9, "a centred pivot leaves the centre on the position");

		sprite.orientation = SpriteOrientation::Ground;
		SpriteTransform const flat = computeSpriteTransform(sprite, camera);
		glm::dvec3 const up = flat.rotation * glm::dvec3 {0.0, 0.0, 1.0};
		glm::dvec3 const top = flat.rotation * glm::dvec3 {0.0, 1.0, 0.0};
		checkNear(up.y, 1.0, 1e-9, "a ground sprite faces up");
		checkNear(top.z, -1.0, 1e-9, "its top points towards -Z");

		sprite.rotationRadians = glm::half_pi<float>();
		glm::dvec3 const turned = computeSpriteTransform(sprite, camera).rotation * glm::dvec3 {0.0, 1.0, 0.0};
		checkNear(std::abs(turned.x), 1.0, 1e-6, "rotation turns it about the vertical");

		// A bottom-centre pivot puts the base of the sprite on the position, so the centre rises.
		sprite.rotationRadians = 0.0f;
		sprite.orientation = SpriteOrientation::Oriented;
		sprite.pivot = {0.5f, 0.0f};
		SpriteTransform const standing = computeSpriteTransform(sprite, camera);
		checkNear(standing.center.y, 1.0 + 2.0, 1e-9, "half the height above the pivot");
	}};

TestCase const textureDefaults {"TextureDescription: linear with mipmaps by default, sprites unlit", []
	{
		TextureDescription const description;
		check(description.filter == TextureFilter::Linear, "linear by default");
		check(description.mipmaps, "mipmaps by default");
		check(!RenderSprite {}.lit, "sprites draw their own colours unless asked to be lit");
		NullRenderer renderer;
		TextureDescription pixelArt = checkerboard(8);
		pixelArt.filter = TextureFilter::Nearest;
		pixelArt.mipmaps = false;
		check(renderer.createTexture(pixelArt).isValid(), "a nearest-filtered, unmipped texture is accepted");
	}};

}

namespace
{

TestCase const meshUpdate {"NullRenderer: a custom mesh is updated in place with the same shape", []
	{
		NullRenderer renderer;
		MeshHandle const mesh = renderer.createMesh(MeshDescription::custom(triangle(), "triangle"));
		MeshData moved = triangle();
		moved.vertices[0].position.x = -2.0f;
		renderer.updateMesh(mesh, moved);
		check(std::get<MeshData>(renderer.mesh(mesh)->geometry).vertices[0].position.x == -2.0f, "new data is held");
		check(renderer.mesh(mesh)->name == "triangle", "name is kept");
		checkEqual(renderer.statistics().meshes, std::size_t {1}, "no new mesh");
		MeshData longer = triangle();
		longer.vertices.push_back(MeshVertex {});
		checkThrows<std::invalid_argument>([&] { renderer.updateMesh(mesh, longer); }, "vertex count must not change");
		MeshData more = triangle();
		more.indices = {0, 1, 2, 0, 2, 1};
		checkThrows<std::invalid_argument>([&] { renderer.updateMesh(mesh, more); }, "index count must not change");
		MeshData mapped = triangle();
		mapped.uvs.resize(3);
		checkThrows<std::invalid_argument>([&] { renderer.updateMesh(mesh, mapped); }, "uvs cannot appear");
		MeshData broken = triangle();
		broken.indices[0] = 9;
		checkThrows<std::invalid_argument>([&] { renderer.updateMesh(mesh, broken); }, "data is validated");
		MeshHandle const cube = renderer.createMesh(MeshDescription::primitive(PrimitiveShape::Cube));
		checkThrows<std::invalid_argument>([&] { renderer.updateMesh(cube, triangle()); }, "primitives cannot be updated");
		renderer.destroyMesh(mesh);
		checkThrows<std::invalid_argument>([&] { renderer.updateMesh(mesh, triangle()); }, "stale handle");
	}};

TestCase const shaderMaterials {"NullRenderer: shader materials need a live shader and live textures", []
	{
		NullRenderer renderer;
		checkThrows<std::invalid_argument>([&] { (void)renderer.createShader({}); }, "both stages are needed");
		ShaderHandle const shader = renderer.createShader({"a.vert.spv", "a.frag.spv", "a"});
		check(shader.isValid(), "handle");
		checkEqual(renderer.statistics().shaders, std::size_t {1}, "one shader");
		TextureDescription heights;
		heights.width = heights.height = 2;
		heights.format = TextureFormat::Rgba16Float;
		heights.rgba8.resize(2 * 2 * 8);
		TextureHandle const texture = renderer.createTexture(heights);
		MaterialDescription description;
		check(!description.lit && !description.shader.isValid(), "off by default");
		description.shader = shader;
		description.shaderTextures[3] = texture;
		MaterialHandle const material = renderer.createMaterial(description);
		RenderScene scene;
		scene.objects.push_back(RenderObject {1, renderer.createMesh(MeshDescription::custom(triangle())), material});
		renderer.render(scene);
		checkEqual(renderer.statistics().drawnObjects, std::size_t {1}, "drawn");
		renderer.destroyTexture(texture);
		renderer.render(scene);
		checkEqual(renderer.statistics().rejectedObjects, std::size_t {1}, "a destroyed texture rejects the object");
		MaterialDescription plain = description;
		plain.shaderTextures = {};
		scene.objects[0].material = renderer.createMaterial(plain);
		renderer.render(scene);
		checkEqual(renderer.statistics().drawnObjects, std::size_t {1}, "drawn without textures");
		renderer.destroyShader(shader);
		renderer.render(scene);
		checkEqual(renderer.statistics().rejectedObjects, std::size_t {1}, "a destroyed shader rejects the object");
		checkThrows<std::invalid_argument>([&] { renderer.destroyShader(shader); }, "double destroy throws");
	}};

TestCase const floatTextures {"TextureDescription: float formats are sized by their texel and take raw pixels", []
	{
		NullRenderer renderer;
		TextureDescription table;
		table.width = 4;
		table.height = 1;
		table.format = TextureFormat::Rgba32Float;
		table.rgba8.resize(4 * 16);
		check(renderer.createTexture(table).isValid(), "32-bit floats");
		table.rgba8.resize(4 * 4);
		checkThrows<std::invalid_argument>([&] { (void)renderer.createTexture(table); }, "wrong byte count");
		TextureDescription file;
		file.path = "image.png";
		file.format = TextureFormat::Rgba16Float;
		checkThrows<std::invalid_argument>([&] { (void)renderer.createTexture(file); }, "no decoded float images");
	}};

// An IRenderer written before updateMesh and shaders existed still compiles, and says so when asked for them.
class OldRenderer final : public IRenderer
{
public:
	MeshHandle createMesh(MeshDescription const&) override { return {}; }
	void destroyMesh(MeshHandle) override {}
	MaterialHandle createMaterial(MaterialDescription const&) override { return {}; }
	void destroyMaterial(MaterialHandle) override {}
	TextureHandle createTexture(TextureDescription const&) override { return {}; }
	void destroyTexture(TextureHandle) override {}
	void resize(std::uint32_t, std::uint32_t) override {}
	void render(RenderScene const&) override {}
	RenderStatistics statistics() const override { return {}; }
};

TestCase const optionalRendererFeatures {"IRenderer: mesh updates and shaders are optional for a renderer", []
	{
		OldRenderer renderer;
		IRenderer& base = renderer;
		checkThrows<std::logic_error>([&] { base.updateMesh({}, triangle()); }, "update");
		checkThrows<std::logic_error>([&] { (void)base.createShader({"a", "b", ""}); }, "create");
		checkThrows<std::logic_error>([&] { base.destroyShader({}); }, "destroy");
	}};

}
