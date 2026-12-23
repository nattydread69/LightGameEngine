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

#pragma once

#include "LightGameEngine/Platform/IPlatform.h"
#include "LightGameEngine/Rendering/IRenderer.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace lge
{

// One image a post-processing pass samples: input i of a pass is binding i of set 0.
struct PostProcessInput
{
	enum class Source
	{
		SceneColor, // the scene, linear RGBA16F
		SceneDepth, // Vulkan depth in .r (0 near, 1 far), nearest filtering
		PassOutput  // the output of the earlier pass `pass`
	};
	Source source = Source::SceneColor;
	std::uint32_t pass = 0;
};

// One full-screen pass. The vertex shader is built in; the fragment shader receives `layout(location = 0) in vec2 uv`, (0, 0) top left.
struct PostProcessPass
{
	std::filesystem::path fragmentShader; // compiled SPIR-V
	float scale = 1.0f;                   // output size relative to the window; ignored for the last pass
	std::vector<PostProcessInput> inputs;
};

struct LightVulkanBackendConfig
{
	std::string title = "LightGameEngine";
	std::uint32_t width = 1280;
	std::uint32_t height = 720;
	// Directory of LightVulkanGraphics' compiled shaders. Empty uses the library's own
	// discovery (LIGHT_VULKAN_GRAPHICS_SHADER_PATH, build tree, install prefix).
	std::filesystem::path shaderDirectory;
	// Forward LightVulkanGraphics' console diagnostics (device selection etc.).
	bool graphicsConsoleOutput = false;
};

// Adapter between the engine and LightVulkanGraphics. One object fulfils both roles
// that the graphics library combines, so there is a single owner:
//   * IPlatform - the window, the frame loop and keyboard/mouse input. The window is
//     created and owned by LightVulkanGraphics; this class owns the library instance.
//   * IRenderer - translates RenderScene snapshots into LightVulkanGraphics objects,
//     custom meshes, lights and screen text.
// No Vulkan, GLFW or LightVulkanGraphics type appears in this header.
//
// Must be created, used and destroyed on one thread (a LightVulkanGraphics rule).
class LightVulkanBackend final : public IPlatform, public IRenderer
{
public:
	explicit LightVulkanBackend(LightVulkanBackendConfig const& config = {});
	~LightVulkanBackend() override;

	// IPlatform
	void run(FrameFunction const& frame) override;
	[[nodiscard]] double timeSeconds() const override;
	void pollInput(InputState& input) override;
	[[nodiscard]] WindowExtent framebufferExtent() const override;
	void requestClose() override;

	// Fullscreen on the primary monitor at its current video mode, or back to the windowed size and place it had before. Call it
	// from the frame callback (run() has shown the window by then), on the thread that owns the backend, not from the constructor's
	// aftermath: on Wayland a window put on a monitor while still hidden reports fullscreen but never takes the monitor's size. The
	// swapchain follows through the library's own resize handling.
	void setFullscreen(bool fullscreen);
	[[nodiscard]] bool isFullscreen() const noexcept;

	// Hides the cursor and keeps it inside the window, so the mouse reports unbounded movement (mouse look); false restores the normal
	// cursor. Call it on the thread that owns the backend, once the window exists (from the frame callback).
	void setCursorCaptured(bool captured);
	[[nodiscard]] bool isCursorCaptured() const noexcept;

	// IRenderer
	MeshHandle createMesh(MeshDescription const& description) override;
	void destroyMesh(MeshHandle mesh) override;
	void updateMesh(MeshHandle mesh, MeshData const& data) override;
	MaterialHandle createMaterial(MaterialDescription const& description) override;
	void destroyMaterial(MaterialHandle material) override;
	TextureHandle createTexture(TextureDescription const& description) override;
	void destroyTexture(TextureHandle texture) override;
	ShaderHandle createShader(ShaderDescription const& description) override;
	void destroyShader(ShaderHandle shader) override;
	void resize(std::uint32_t width, std::uint32_t height) override;
	void render(RenderScene const& scene) override;
	[[nodiscard]] RenderStatistics statistics() const override;

	// Whether setPostProcess() can work: LightVulkanGraphics offers post-processing and was built with its GUI layer, which draws
	// screen text after the passes, so text is not affected by them.
	[[nodiscard]] bool supportsPostProcessing() const noexcept;
	// Draws the scene into an off-screen target and runs these passes over it; the last one writes the window. An empty list restores
	// direct drawing. This rebuilds pipelines, so call it when the setting changes, not every frame. Throws std::invalid_argument for a
	// bad chain and std::runtime_error if the device or library cannot do it.
	void setPostProcess(std::vector<PostProcessPass> const& passes);

	// Whether the window encodes colours to sRGB when it stores them. True: write linear colours (the usual case). False: what a shader or a
	// vertex colour writes is shown as it is, so encode it yourself. Always false with a LightVulkanGraphics too old to say (before 3.6).
	[[nodiscard]] bool swapchainIsSrgb() const noexcept;

	// Writes the next presented frame to a PNG file (for documentation and automated
	// visual checks). The file is written during a later frame.
	void requestScreenshot(std::filesystem::path const& path);
	// Number of screenshots written successfully so far.
	[[nodiscard]] std::uint32_t screenshotsWritten() const noexcept;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

}
