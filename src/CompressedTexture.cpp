#include "osgx/CompressedTexture.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/GLExtensions>
#include <osg/GL>
#include <osg/Notify>
#include <osg/State>

OSGX_ENABLE_WARNINGS

#ifndef GL_TEXTURE_MAX_LEVEL
# define GL_TEXTURE_MAX_LEVEL 0x813D
#endif

#include <algorithm>
#include <limits>

namespace osgx {

bool isBC7(GLenum format) {
	return format == GL_COMPRESSED_RGBA_BPTC_UNORM ||
		format == GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM;
}

bool isBPTC(const osg::Image& image) {
	return
		isBC7(static_cast<GLenum>(image.getPixelFormat())) ||
		isBC7(static_cast<GLenum>(image.getInternalTextureFormat()))
	;
}

GLenum compressedFormatFor(GLenum format, bool sRGB) {
	static constexpr GLenum formats[][2] = {
		{GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_COMPRESSED_SRGB_S3TC_DXT1_EXT},
		{GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT},
		{GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT},
		{GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT},
		{GL_COMPRESSED_RGBA_BPTC_UNORM, GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM}
	};

	for(const auto& [linear, srgb] : formats) {
		if(format == linear || format == srgb) return sRGB ? srgb : linear;
	}

	return format;
}

namespace {

// Bytes per 4x4 block of the formats OSG can't upload itself; 0 for any other.
std::size_t blockBytes(GLenum format) {
	switch(format) {
		case GL_COMPRESSED_SRGB_S3TC_DXT1_EXT:
		case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT:
			return 8;

		case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT:
		case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT:
		case GL_COMPRESSED_RGBA_BPTC_UNORM:
		case GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM:
			return 16;

		default:
			return 0;
	}
}

bool supportsBPTC(const osg::State& state) {
	return osg::isGLExtensionOrVersionSupported(
		state.getContextID(), "GL_ARB_texture_compression_bptc", 4.2f
	);
}

class CompressedSubloadCallback: public osg::Texture2D::SubloadCallback {
public:
	void load(const osg::Texture2D& texture, osg::State& state) const override {
		upload(texture, state, false);
	}

	void subload(const osg::Texture2D& texture, osg::State& state) const override {
		const osg::Image* image = texture.getImage();

		if(!image || texture.getModifiedCount(state.getContextID()) == image->getModifiedCount()) return;

		if(upload(texture, state, true)) {
			texture.getModifiedCount(state.getContextID()) = image->getModifiedCount();
		}
	}

private:
	static bool upload(const osg::Texture2D& texture, osg::State& state, bool subload) {
		const osg::Image* image = texture.getImage();

		if(!image || !image->data()) return false;

		const GLenum format = static_cast<GLenum>(image->getInternalTextureFormat());

		const std::size_t bytesPerBlock = blockBytes(format);

		if(!bytesPerBlock) return false;

		const osg::GLExtensions* extensions = state.get<osg::GLExtensions>();

		if(
			!(isBC7(format) ? supportsBPTC(state) : extensions->isTextureCompressionS3TCSupported) ||
			!extensions->isCompressedTexImage2DSupported() ||
			!extensions->isCompressedTexSubImage2DSupported()
		) {
			OSG_WARN
				<< "osgx::makeCompressedTexture2D: " << (isBC7(format) ? "BPTC" : "S3TC")
				<< " is unavailable in the current GL context" << std::endl
			;

			return false;
		}

		const unsigned int levels = image->getNumMipmapLevels();
		int width = image->s();
		int height = image->t();
		std::size_t expectedOffset = 0;

		if(width <= 0 || height <= 0) return false;

		// Without this, an image whose mip chain stops before 1x1 is incomplete, and samples as black.
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(levels) - 1);

		for(unsigned int level = 0; level < levels; level++) {
			const std::size_t blockWidth = static_cast<std::size_t>((width + 3) / 4);
			const std::size_t blockHeight = static_cast<std::size_t>((height + 3) / 4);
			const std::size_t bytes = blockWidth * blockHeight * bytesPerBlock;
			const std::size_t offset = image->getMipmapOffset(level);

			if(bytes > static_cast<std::size_t>(std::numeric_limits<GLsizei>::max()) || offset != expectedOffset) {
				OSG_WARN << "osgx::makeCompressedTexture2D: invalid mip chain" << std::endl;

				return false;
			}

			if(subload) extensions->glCompressedTexSubImage2D(
				GL_TEXTURE_2D,
				static_cast<GLint>(level),
				0,
				0,
				width,
				height,
				format,
				static_cast<GLsizei>(bytes),
				image->data() + offset
			);

			else extensions->glCompressedTexImage2D(
				GL_TEXTURE_2D,
				static_cast<GLint>(level),
				format,
				width,
				height,
				0,
				static_cast<GLsizei>(bytes),
				image->data() + offset
			);

			width = std::max(width >> 1, 1);
			height = std::max(height >> 1, 1);
			expectedOffset += bytes;
		}

		return true;
	}
};

}

osg::ref_ptr<osg::Texture2D> makeCompressedTexture2D(osg::Image* image) {
	if(!image) return nullptr;

	auto texture = make_ref<osg::Texture2D>(image);
	const GLenum format = static_cast<GLenum>(image->getInternalTextureFormat());

	if(blockBytes(format)) {
		texture->setInternalFormat(static_cast<GLint>(format));
		texture->setTextureSize(image->s(), image->t());
		texture->setNumMipmapLevels(image->getNumMipmapLevels());
		texture->setUseHardwareMipMapGeneration(false);
		texture->setSubloadCallback(new CompressedSubloadCallback);
	}

	return texture;
}

}
