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

#include "LightGameEngine/Rendering/RenderResources.h"
#include "LightGameEngine/Rendering/RenderScene.h"

#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace lge
{

struct RenderStatistics
{
	std::uint64_t framesRendered = 0;
	// Counts for the most recent frame.
	std::size_t submittedObjects = 0;
	std::size_t drawnObjects = 0;
	// Objects skipped because their mesh or material handle was stale or invalid.
	std::size_t rejectedObjects = 0;
	std::size_t lights = 0;
	std::size_t texts = 0;
	// Sprites submitted, drawn, and skipped for a stale texture handle in the latest frame.
	std::size_t submittedSprites = 0;
	std::size_t drawnSprites = 0;
	std::size_t rejectedSprites = 0;
	// Live resources.
	std::size_t meshes = 0;
	std::size_t materials = 0;
	std::size_t textures = 0;
	std::size_t shaders = 0;
};

// Backend-independent renderer. The game engine talks only to this interface.
//
// Ownership: the renderer owns every mesh and material it creates; callers hold
// handles. Destroying a resource invalidates its handle immediately, and objects
// still referencing it are skipped (and counted as rejected) rather than causing
// errors. Backends must defer releasing GPU memory until frames that may still
// reference it have finished executing.
class IRenderer
{
public:
	IRenderer() = default;
	IRenderer(IRenderer const&) = delete;
	IRenderer& operator=(IRenderer const&) = delete;
	virtual ~IRenderer() = default;

	virtual MeshHandle createMesh(MeshDescription const& description) = 0;
	virtual void destroyMesh(MeshHandle mesh) = 0;
	// Replaces the vertices and indices of a custom mesh, keeping its handle: the cheap path for a mesh that changes often, such as a CPU
	// animation. Throws std::invalid_argument for a stale handle, a primitive mesh or data that fails validateMeshUpdate(), and
	// std::logic_error if this renderer does not support it.
	virtual void updateMesh(MeshHandle mesh, MeshData const& data)
	{
		(void)mesh;
		(void)data;
		throw std::logic_error("IRenderer::updateMesh: not supported by this renderer");
	}
	virtual MaterialHandle createMaterial(MaterialDescription const& description) = 0;
	virtual void destroyMaterial(MaterialHandle material) = 0;
	// Throws std::invalid_argument for a bad description and std::runtime_error if an image file
	// cannot be read or decoded.
	virtual TextureHandle createTexture(TextureDescription const& description) = 0;
	// Sprites still using it are skipped (and counted as rejected), like stale meshes.
	virtual void destroyTexture(TextureHandle texture) = 0;
	// Application shaders (MaterialDescription::shader). Throws std::invalid_argument for a bad description, std::runtime_error if a file is
	// not readable SPIR-V, and std::logic_error if this renderer does not support them.
	virtual ShaderHandle createShader(ShaderDescription const& description)
	{
		(void)description;
		throw std::logic_error("IRenderer::createShader: not supported by this renderer");
	}
	// Objects whose material still uses it are skipped (and counted as rejected), like stale meshes.
	virtual void destroyShader(ShaderHandle shader)
	{
		(void)shader;
		throw std::logic_error("IRenderer::destroyShader: not supported by this renderer");
	}

	// Informs the renderer of the drawable size in pixels.
	virtual void resize(std::uint32_t width, std::uint32_t height) = 0;
	// Submits one frame. The scene is only read during the call.
	virtual void render(RenderScene const& scene) = 0;

	[[nodiscard]] virtual RenderStatistics statistics() const = 0;
};

}
