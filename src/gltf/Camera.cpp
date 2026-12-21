#include "osgx/gltf/Camera.hpp"

#include "tg3_util.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Math>
#include <osg/Matrixd>
#include <osg/Notify>
#include <osg/Quat>
#include <osg/io_utils>
#include <osg/Vec3d>

OSGX_ENABLE_WARNINGS

#include <cstdint>
#include <fstream>
#include <iomanip>

namespace osgx::gltf {

namespace {

// glTF is Y-up; OSG content from the loader is Z-up. Both are rotations (no handedness change),
// so cross products carry over.
osg::Vec3d toZUp(double x, double y, double z) {
	return osg::Vec3d(x, -z, y);
}

osg::Vec3d toYUp(const osg::Vec3d& v) {
	return osg::Vec3d(v.x(), v.z(), -v.y());
}

}

osg::Matrixd Camera::getProjectionMatrix() const {
	return osg::Matrixd::perspective(fovy, aspectRatio, zNear, zFar);
}

std::optional<Camera> loadCamera(const std::string& path) {
	tinygltf3::Model document;
	tinygltf3::ErrorStack errors;
	tg3_parse_options opts;

	tg3_parse_options_init(&opts);

	opts.fs.read_file = &detail::tg3_read_file;
	opts.fs.free_file = &detail::tg3_free_file;

	if(tinygltf3::parse_file(document, errors, path.c_str(), &opts) != TG3_OK || errors.has_error()) {
		OSG_WARN << "osgx::gltf::loadCamera: failed to read " << path << std::endl;

		for(std::uint32_t i = 0; i < errors.count(); i++) {
			const tg3_error_entry* entry = errors.entry(i);

			if(entry->severity == TG3_SEVERITY_ERROR) {
				OSG_WARN
					<< "osgx::gltf::loadCamera: " << path << ": "
					<< (entry->message ? entry->message : "") << std::endl
				;
			}
		}

		return std::nullopt;
	}

	const tg3_node* node = nullptr;

	for(std::uint32_t i = 0; i < document->nodes_count; i++) {
		if(document->nodes[i].camera >= 0) {
			node = &document->nodes[i];

			break;
		}
	}

	if(!node) {
		OSG_WARN << "osgx::gltf::loadCamera: no camera node in " << path << std::endl;

		return std::nullopt;
	}

	const auto cameraIndex = static_cast<std::uint32_t>(node->camera);

	if(cameraIndex >= document->cameras_count) {
		OSG_WARN << "osgx::gltf::loadCamera: invalid camera index in " << path << std::endl;

		return std::nullopt;
	}

	const auto& perspective = document->cameras[cameraIndex].perspective;

	if(
		perspective.yfov <= 0.0 ||
		perspective.aspect_ratio < 0.0 ||
		perspective.znear <= 0.0 ||
		perspective.zfar <= perspective.znear
	) {
		OSG_WARN << "osgx::gltf::loadCamera: unsupported projection (needs a perspective camera "
			"with yfov, znear and a finite zfar): " << path << std::endl;

		return std::nullopt;
	}

	// tinygltf fills in the translation/rotation/scale defaults, so has_matrix is what tells the two
	// forms apart. Scale doesn't matter to a camera, and normalizing below removes a matrix's.
	osg::Matrixd matrix;

	if(node->has_matrix) matrix.set(node->matrix);
	else {
		matrix.makeRotate(osg::Quat(
			node->rotation[0],
			node->rotation[1],
			node->rotation[2],
			node->rotation[3]
		));
		matrix.setTrans(node->translation[0], node->translation[1], node->translation[2]);
	}

	const double* m = matrix.ptr();

	osg::Vec3d eye = toZUp(m[12], m[13], m[14]);
	osg::Vec3d forward = toZUp(-m[8], -m[9], -m[10]);
	osg::Vec3d up = toZUp(m[4], m[5], m[6]);

	if(forward.normalize() == 0.0 || up.normalize() == 0.0) {
		OSG_WARN << "osgx::gltf::loadCamera: degenerate camera matrix in " << path << std::endl;

		return std::nullopt;
	}

	Camera camera;

	camera.viewpoint = {eye, eye + forward, up};
	camera.fovy = osg::RadiansToDegrees(perspective.yfov);

	// Optional in glTF (0 here if omitted): keep Camera's default then.
	if(perspective.aspect_ratio > 0.0) camera.aspectRatio = perspective.aspect_ratio;

	camera.zNear = perspective.znear;
	camera.zFar = perspective.zfar;

	OSG_NOTICE
		<< "osgx::gltf::loadCamera: loaded \"" << path
		<< "\" (eye=" << eye
		<< ", forward=" << forward
		<< ", up=" << up
		<< ", fovy=" << camera.fovy
		<< ", aspectRatio=" << camera.aspectRatio
		<< ", zNear=" << camera.zNear
		<< ", zFar=" << camera.zFar << ")"
		<< std::endl
	;

	return camera;
}

bool saveCamera(const std::string& path, const Camera& camera) {
	const osgx::Viewpoint& v = camera.viewpoint;

	osg::Vec3d forward = v.center - v.eye;
	osg::Vec3d right = forward ^ v.up;

	if(forward.normalize() == 0.0 || right.normalize() == 0.0) {
		OSG_WARN << "osgx::gltf::saveCamera: degenerate viewpoint (center == eye, or up parallel "
			"to the view direction)" << std::endl;

		return false;
	}

	const osg::Vec3d up = right ^ forward;

	// Camera-to-world columns, column-major: right, up, back (-forward), eye.
	const osg::Vec3d columns[4] = {toYUp(right), toYUp(up), toYUp(-forward), toYUp(v.eye)};

	std::ofstream file(path);

	if(!file) {
		OSG_WARN << "osgx::gltf::saveCamera: cannot write " << path << std::endl;

		return false;
	}

	file << std::setprecision(17);

	file << R"JSON({
	"asset": {"version": "2.0", "generator": "osgx::gltf::saveCamera"},
	"scene": 0,
	"scenes": [{"nodes": [0]}],
	"nodes": [{
		"camera": 0,
		"matrix": [)JSON";

	for(std::size_t c = 0; c < 4; c++) {
		const double w = c == 3 ? 1.0 : 0.0;

		file << (c ? ", " : "") << columns[c].x() << ", " << columns[c].y() << ", " << columns[c].z()
			<< ", " << w;
	}

	file << R"JSON(]
	}],
	"cameras": [{
		"type": "perspective",
		"perspective": {)JSON";

	file << R"JSON("yfov": )JSON" << osg::DegreesToRadians(camera.fovy)
		<< R"JSON(, "aspectRatio": )JSON" << camera.aspectRatio
		<< R"JSON(, "znear": )JSON" << camera.zNear
		<< R"JSON(, "zfar": )JSON" << camera.zFar;

	file << R"JSON(}
	}]
}
)JSON";

	if(!file) {
		OSG_WARN << "osgx::gltf::saveCamera: failed writing " << path << std::endl;

		return false;
	}

	return true;
}

}
