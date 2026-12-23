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

#include "LightGameEngine/Rendering/IRenderer.h"
#include "LightGameEngine/Rendering/ResourceHandle.h"

#include <cstdint>
#include <vector>

namespace lge
{

// Renderer that draws nothing. It creates no window and no graphics context, but it
// validates every submission exactly as a real backend would (handle validity, mesh
// data) and records statistics, so engine and game logic can be tested on machines
// without a GPU. It does not emulate any part of a graphics pipeline.
class NullRenderer final : public IRenderer
{
public:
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

	[[nodiscard]] std::uint32_t width() const noexcept
	{
		return width_;
	}
	[[nodiscard]] std::uint32_t height() const noexcept
	{
		return height_;
	}
	[[nodiscard]] std::uint64_t resizeCount() const noexcept
	{
		return resizeCount_;
	}
	[[nodiscard]] ShaderDescription const* shader(ShaderHandle handle) const noexcept
	{
		return shaders_.get(handle);
	}
	// Copy of the most recent submission, for test assertions.
	[[nodiscard]] RenderScene const& lastScene() const noexcept
	{
		return lastScene_;
	}
	[[nodiscard]] MeshDescription const* mesh(MeshHandle handle) const noexcept
	{
		return meshes_.get(handle);
	}
	[[nodiscard]] MaterialDescription const* material(MaterialHandle handle) const noexcept
	{
		return materials_.get(handle);
	}
	[[nodiscard]] TextureDescription const* texture(TextureHandle handle) const noexcept
	{
		return textures_.get(handle);
	}

private:
	HandlePool<MeshTag, MeshDescription> meshes_;
	HandlePool<MaterialTag, MaterialDescription> materials_;
	HandlePool<TextureTag, TextureDescription> textures_;
	HandlePool<ShaderTag, ShaderDescription> shaders_;
	RenderStatistics statistics_;
	RenderScene lastScene_;
	std::uint32_t width_ = 0;
	std::uint32_t height_ = 0;
	std::uint64_t resizeCount_ = 0;
};

}
