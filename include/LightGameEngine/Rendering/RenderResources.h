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

#include "LightGameEngine/Rendering/ResourceHandle.h"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

namespace lge
{

// Built-in unit-sized shapes centred on the origin (a cube spans -0.5..0.5; a sphere
// has diameter 1; cylinders, cones and capsules are 1 tall along +Y). Scale them with
// the object transform. Backends may render these with shared instanced geometry.
enum class PrimitiveShape : std::uint8_t
{
	Cube,
	Sphere,
	Cylinder,
	Cone,
	Capsule,
	// Hexagonal prism, 1 tall along +Y, filling the same unit footprint as a cylinder.
	Hex,
	// Flat square in the XZ plane, 1 x 1 centred on the origin, facing +Y (see unitPlaneMesh for the uvs). Scale x and z to size it.
	Plane
};

struct MeshVertex
{
	glm::vec3 position {0.0f};
	glm::vec3 normal {0.0f, 1.0f, 0.0f};
	glm::vec4 color {1.0f};
};

// CPU-side indexed triangle list. Counter-clockwise front faces.
struct MeshData
{
	std::vector<MeshVertex> vertices;
	std::vector<std::uint32_t> indices;
	// Empty, or one texture coordinate per vertex.
	std::vector<glm::vec2> uvs;
};

// The geometry of PrimitiveShape::Plane: four vertices at (+-0.5, 0, +-0.5), normal +Y, counter-clockwise seen from +Y.
// UVs use u = x + 0.5, v = z + 0.5 (u toward +X, v toward +Z).
[[nodiscard]] MeshData unitPlaneMesh();

// Throws std::invalid_argument for empty data, incomplete triangles, out-of-range
// indices or non-finite attributes. Both backends validate with this function.
void validateMeshData(MeshData const& data);

// The check behind IRenderer::updateMesh: `replacement` is valid mesh data with the same number of vertices and of indices as `current`, and has
// uvs if and only if `current` does. Throws std::invalid_argument otherwise.
void validateMeshUpdate(MeshData const& current, MeshData const& replacement);

struct MeshDescription
{
	std::variant<PrimitiveShape, MeshData> geometry = PrimitiveShape::Cube;
	// For diagnostics only.
	std::string name;

	[[nodiscard]] static MeshDescription primitive(PrimitiveShape const shape, std::string name = {})
	{
		return MeshDescription {shape, std::move(name)};
	}

	[[nodiscard]] static MeshDescription custom(MeshData data, std::string name = {})
	{
		return MeshDescription {std::move(data), std::move(name)};
	}

	[[nodiscard]] bool isPrimitive() const noexcept
	{
		return std::holds_alternative<PrimitiveShape>(geometry);
	}
};

// Application shaders for custom meshes (IRenderer::createShader), as compiled SPIR-V files. See docs/rendering.md for their interface.
struct ShaderDescription
{
	std::filesystem::path vertexSpirvPath;
	std::filesystem::path fragmentSpirvPath;
	// For diagnostics only.
	std::string name;
};

void validateShaderDescription(ShaderDescription const& description);

inline constexpr std::size_t materialShaderTextureCount = 8;
inline constexpr std::size_t materialShaderParameterCount = 32;

struct MaterialDescription
{
	// Linear RGBA multiplied with the mesh's vertex colours.
	glm::vec4 baseColor {1.0f};
	// 0 = fully lit, 1 = drawn at full colour regardless of lighting.
	float emissive = 0.0f;
	// Optional texture as a resolved filesystem path (see AssetManager::resolve).
	// Supported on instanced primitive meshes; empty means untextured. Custom meshes use customMeshTexture.
	std::filesystem::path texture;
	glm::vec2 textureTiling {1.0f};
	std::string name;
	// For custom meshes (including Plane), blend vertex and base-colour alpha over the scene. Other built-in
	// primitives use the instanced shape path and do not support this option.
	bool customMeshAlphaBlending = false;
	// Optional texture for custom meshes with UVs. It must outlive the material's use.
	TextureHandle customMeshTexture;
	// For custom meshes (including Plane): light them with the scene's lights and ambient light, receive their shadows and, unless blended,
	// cast shadows. Off (the default), custom meshes keep the backend's simple fixed shading. An emissive material stays unlit.
	bool lit = false;
	// For custom meshes: draw with these application shaders instead of the built-in ones. `lit` then only controls whether the mesh casts
	// shadows; `customMeshTexture` and `emissive` are not used.
	ShaderHandle shader;
	// Read by `shader`, at descriptor set 1, bindings 0 to 7. Unset entries read white.
	std::array<TextureHandle, materialShaderTextureCount> shaderTextures {};
	// Read by `shader`: 128 bytes, as texels 0 to 7 of a 9 x 1 RGBA32F texture at descriptor set 1, binding 8. Texel 8.xyz is the world
	// position of the backend's render origin: the shader's positions are relative to it (world = shader position + origin).
	std::array<float, materialShaderParameterCount> shaderParameters {};
};

// How a texture is sampled when magnified or minified.
enum class TextureFilter : std::uint8_t
{
	// Smooth: blends neighbouring texels. The default.
	Linear,
	// Hard texel edges, for pixel art.
	Nearest
};

// A 2D image for sprites and custom meshes. Give a file path, encoded image bytes or raw pixels.
// Pixels are tightly packed 8-bit RGBA, first row at the top of the image.
enum class TextureFormat : std::uint8_t
{
	// 8 bits per channel; `srgb` says how to read it.
	Rgba8,
	// 16-bit (half) floats, 8 bytes per texel: height, HDR and data textures. Never sRGB, no mipmaps.
	Rgba16Float,
	// 32-bit floats, 16 bytes per texel: parameter tables. Never sRGB, no mipmaps, sampled Nearest.
	Rgba32Float
};

[[nodiscard]] std::size_t textureTexelBytes(TextureFormat format) noexcept;

struct TextureDescription
{
	// Resolved filesystem path (see AssetManager::resolve); PNG, JPEG, BMP and TGA are decoded.
	std::filesystem::path path;
	std::uint32_t width = 0;
	std::uint32_t height = 0;
	std::vector<std::uint8_t> rgba8;
	// Colour images are sRGB (the default); set false for masks and data.
	bool srgb = true;
	TextureFilter filter = TextureFilter::Linear;
	// Build smaller versions for distant or shrunk drawing. Turn off for pixel art and sprite sheets that are
	// never minified, where averaging neighbouring cells would blur their edges.
	bool mipmaps = true;
	std::string name;
	// Encoded image bytes are an alternative to path or raw RGBA pixels.
	std::vector<std::uint8_t> encoded;
	// Repeat coordinates outside 0..1; sprites default to clamping.
	bool repeat = false;
	// The float formats take raw pixels only: `rgba8` then holds width * height * textureTexelBytes(format) bytes.
	TextureFormat format = TextureFormat::Rgba8;
};

// Throws std::invalid_argument unless exactly one of path, encoded bytes and pixels is given and any pixels
// match width * height * 4. Both backends validate with this function.
void validateTextureDescription(TextureDescription const& description);

}
