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

// Pixel checks of the Vulkan backend's application shaders, scene-lit custom meshes, in-place mesh updates and swapchain query. Needs a display
// and a Vulkan device. Run with: ctest --test-dir build -L vulkan

#include "LightGameEngine/Backends/LightVulkanBackend.h"

#include <ImageLoad.h>
#include <VolumeRendering.h> // feature macros

#include <cmath>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace lge;

#if !defined(LVG_HAS_SCENE_LIT) || !defined(LVG_HAS_CUSTOM_TEXTURED)

int main()
{
	std::cout << "skipped: this LightVulkanGraphics is too old for scene-lit and application-shader materials\n";
	return 77;
}

#else

namespace
{

// A quad facing the camera, centred on (x, 0, 0).
MeshData quad(float const x, glm::vec3 const colour)
{
	MeshData data;
	for (glm::vec2 const corner : {glm::vec2 {-1.0f, -1.0f}, glm::vec2 {1.0f, -1.0f}, glm::vec2 {1.0f, 1.0f}, glm::vec2 {-1.0f, 1.0f}})
	{
		data.vertices.push_back(MeshVertex {{x + corner.x * 0.8f, corner.y * 0.8f, 0.0f}, {0.0f, 0.0f, 1.0f}, glm::vec4 {colour, 1.0f}});
		data.uvs.push_back(corner * 0.5f + 0.5f);
	}
	data.indices = {0, 1, 2, 0, 2, 3};
	return data;
}

TextureDescription texel(std::uint8_t const red)
{
	TextureDescription description;
	description.width = description.height = 1;
	description.rgba8 = {red, 0, 0, 255};
	description.srgb = false;
	description.mipmaps = false;
	return description;
}

struct Step
{
	std::string name;
	std::function<void()> prepare;
	// The linear colours expected where the camera sees (-1.2, 0, 0) and (1.2, 0, 0).
	glm::vec3 left {0.0f};
	glm::vec3 right {0.0f};
};

int encoded(float const linear, bool const srgb)
{
	float const value = !srgb ? linear : linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
	return static_cast<int>(std::lround(value * 255.0f));
}

}

int main(int const argc, char** const argv)
{
	if (argc != 4)
	{
		std::cerr << "usage: VulkanRenderingTests output-directory vertex.spv fragment.spv\n";
		return EXIT_FAILURE;
	}
	try
	{
		std::filesystem::path const output = argv[1];
		std::filesystem::create_directories(output);
		LightVulkanBackendConfig config;
		config.width = 320;
		config.height = 320;
		LightVulkanBackend backend(config);

		ShaderHandle const shader = backend.createShader({argv[2], argv[3], "test"});
		bool refused = false;
		try
		{
			(void)backend.createShader({std::filesystem::path(argv[0]), argv[3], "not SPIR-V"});
		}
		catch (std::runtime_error const&)
		{
			refused = true;
		}
		if (!refused) throw std::runtime_error("a file that is not SPIR-V was accepted");

		glm::vec3 const colour {0.5f, 0.25f, 0.125f};
		glm::vec3 const reversed {colour.b, colour.g, colour.r};
		MeshHandle const leftMesh = backend.createMesh(MeshDescription::custom(quad(-1.2f, colour)));
		MeshHandle const rightMesh = backend.createMesh(MeshDescription::custom(quad(1.2f, colour)));
		MaterialDescription unlitDescription;
		unlitDescription.emissive = 1.0f;
		MaterialHandle const unlit = backend.createMaterial(unlitDescription);
		MaterialDescription fixedDescription;
		MaterialHandle const fixedLight = backend.createMaterial(fixedDescription);
		MaterialDescription litDescription;
		litDescription.lit = true;
		MaterialHandle const lit = backend.createMaterial(litDescription);
		// For the shadow check: a wall behind everything, and a small quad that stands in front of its right-hand probe only.
		MeshData wallData = quad(0.0f, colour);
		for (MeshVertex& vertex : wallData.vertices) vertex.position *= 6.0f;
		MeshData casterData = quad(0.0f, colour);
		for (MeshVertex& vertex : casterData.vertices) vertex.position = vertex.position * 0.25f + glm::vec3 {1.2f, 0.0f, 0.0f};
		MeshHandle const wall = backend.createMesh(MeshDescription::custom(wallData));
		MeshHandle const caster = backend.createMesh(MeshDescription::custom(casterData));
		TextureHandle const first = backend.createTexture(texel(255));
		TextureHandle const last = backend.createTexture(texel(128));
		MaterialDescription shadedDescription;
		shadedDescription.shader = shader;
		shadedDescription.shaderTextures[0] = first;
		shadedDescription.shaderTextures[7] = last;
		shadedDescription.shaderParameters[0] = 0.6f;
		shadedDescription.shaderParameters[1] = 0.8f;
		shadedDescription.shaderParameters[31] = 0.3f;
		MaterialHandle const shaded = backend.createMaterial(shadedDescription);

		RenderScene scene;
		scene.camera.position = {0.0, 0.0, 5.0};
		scene.environment.clearColor = {0.0f, 0.0f, 0.0f};
		scene.environment.ambientLight = {0.4f, 0.4f, 0.4f};
		RenderLight dark; // replaces the library's default light
		dark.intensity = 0.0f;
		scene.lights = {dark};
		auto const show = [&](MaterialHandle const left, MaterialHandle const right)
		{
			scene.objects = {RenderObject {1, leftMesh, left}, RenderObject {2, rightMesh, right}};
		};

		glm::vec3 const black {0.0f};
		// custom_mesh.frag's fixed light on a face towards +Z.
		float const fixedShade = 0.25f + 0.75f * glm::normalize(glm::vec3 {0.35f, 0.8f, 0.45f}).z;
		// The highlight of that sun on a lit mesh (roughness 0.8, as flexible_shape.frag lights a cube), seen at the left probe.
		float const half = std::cos(0.5f * std::atan(1.2f / 5.0f));
		float const highlight = 0.3f * 0.2f * std::pow(half, glm::mix(4.0f, 32.0f, 0.2f));
		std::vector<Step> const steps {
			{"unlit", [&] { show(unlit, unlit); }, colour, colour},
			{"lit", [&] { show(lit, fixedLight); }, colour * 0.4f, colour * fixedShade},
			{"shader", [&] { show(shaded, unlit); }, {0.6f, 0.8f * 128.0f / 255.0f, 0.3f}, colour},
			{"updated",
				[&]
				{
					// Both quads move to the right of their old places: the left one out of sight of the left probe.
					show(unlit, unlit);
					backend.updateMesh(leftMesh, quad(-4.0f, colour));
					backend.updateMesh(rightMesh, quad(1.2f, reversed));
				},
				black, {0.125f, 0.25f, 0.5f}},
			{"updated-again", [&] { backend.updateMesh(leftMesh, quad(-1.2f, reversed)); }, {0.125f, 0.25f, 0.5f}, {0.125f, 0.25f, 0.5f}},
			// 2048 m away the render origin moves, which the shader is told.
			{"far-away",
				[&]
				{
					show(shaded, unlit);
					backend.updateMesh(rightMesh, quad(1.2f, colour));
					scene.camera.position.x = 2048.0;
					for (RenderObject& object : scene.objects) object.position.x = 2048.0;
				},
				{0.6f, 0.8f * 128.0f / 255.0f, 0.8f}, colour},
			// Meshes only, with the render origin 1024 m from the camera: the small quad in front of the wall shadows its middle.
			{"mesh-shadow",
				[&]
				{
					scene.camera.position.x = -1.0;
					scene.objects = {RenderObject {3, wall, lit, {-1.0, 0.0, 0.0}}, RenderObject {4, caster, lit, {-1.0, 0.0, 1.5}}};
					RenderLight sun;
					sun.direction = {0.0f, 0.0f, -1.0f};
					sun.intensity = 0.3f;
					sun.castsShadow = true;
					sun.shadowStrength = 1.0f;
					scene.lights = {sun};
				},
				colour * 0.7f + glm::vec3 {highlight}, colour * 0.4f},
			{"texture-destroyed", [&] { show(shaded, unlit); scene.camera.position.x = 0.0; scene.lights = {dark}; backend.destroyTexture(last); }, black, colour},
		};

		std::size_t step = 0;
		int frame = 0;
		std::uint32_t written = 0;
		std::string failure;
		backend.run([&]
			{
				try
				{
					if (step == steps.size())
					{
						return false;
					}
					std::filesystem::path const file = output / (steps[step].name + ".png");
					if (frame == 0)
					{
						steps[step].prepare();
					}
					backend.render(scene);
					// A few frames first, so that every frame in flight has drawn this step.
					if (++frame == 5)
					{
						written = backend.screenshotsWritten();
						backend.requestScreenshot(file);
					}
					if (frame > 5 && backend.screenshotsWritten() > written)
					{
						lightGraphics::ImageRgba image;
						std::string error;
						if (!lightGraphics::loadImageRgba(file.string(), image, &error)) throw std::runtime_error(error);
						// Vertical field of view 60 degrees from 5 units away.
						double const halfHeight = 5.0 * std::tan(glm::radians(30.0));
						double const halfWidth = halfHeight * image.width / image.height;
						auto const probe = [&](double const x, glm::vec3 const expected)
						{
							auto const column = static_cast<std::size_t>((x / halfWidth * 0.5 + 0.5) * image.width);
							std::size_t const offset = (static_cast<std::size_t>(image.height / 2) * static_cast<std::size_t>(image.width) + column) * 4;
							for (int c = 0; c < 3; ++c)
							{
								int const wanted = encoded(expected[c], backend.swapchainIsSrgb());
								int const found = image.rgba.at(offset + static_cast<std::size_t>(c));
								if (std::abs(wanted - found) > 2)
								{
									throw std::runtime_error(steps[step].name + " at x " + std::to_string(x) + ", channel " + std::to_string(c)
										+ ": expected " + std::to_string(wanted) + ", found " + std::to_string(found));
								}
							}
						};
						probe(-1.2, steps[step].left);
						probe(1.2, steps[step].right);
						std::cout << steps[step].name << " ok\n";
						++step;
						frame = 0;
					}
					if (frame > 200) throw std::runtime_error("no screenshot for " + steps[step].name);
					return true;
				}
				catch (std::exception const& error)
				{
					failure = error.what();
					return false;
				}
			});
		if (!failure.empty()) throw std::runtime_error(failure);
		if (step != steps.size()) throw std::runtime_error("the window closed early");
		std::cout << "Vulkan rendering tests passed (swapchain " << (backend.swapchainIsSrgb() ? "sRGB" : "UNORM") << ")\n";
		return EXIT_SUCCESS;
	}
	catch (std::exception const& error)
	{
		std::cerr << error.what() << "\n";
		return EXIT_FAILURE;
	}
}

#endif
