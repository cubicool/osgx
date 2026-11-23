#pragma once

#include "osgx/Viewpoint.hpp"
#include "osgx/Warnings.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Matrixd>

OSGX_ENABLE_WARNINGS

#include <optional>
#include <string>

namespace osgx::gltf {

// A glTF perspective camera, in OSG's Z-up basis (the loader's Y-up to Z-up rotation applied).
//
// The file format is the Khronos glTF-Sample-Viewer's camera export: the first node with a
// `camera`, placed by a 4x4 `matrix` (camera-to-world: column 1 = up, column 2 = -forward,
// column 3 = eye), referencing a `perspective` camera with `yfov`, `aspectRatio`, `znear` and a
// finite `zfar`. TRS nodes, orthographic cameras, and an omitted aspect ratio or zfar are
// rejected.
//
// A glTF camera has no focus distance, so `viewpoint.center` is one unit in front of the eye; use
// Viewpoint::withPivot() before handing it to an orbit-style manipulator.
struct Camera {
	osgx::Viewpoint viewpoint;
	double fovy = 45.0; // vertical, degrees
	double aspectRatio = 1.0;
	double zNear = 0.1;
	double zFar = 1000.0;

	osg::Matrixd getViewMatrix() const { return viewpoint.getViewMatrix(); }
	osg::Matrixd getProjectionMatrix() const;
};

// Reads `path` (.gltf or .glb) and logs the loaded pose (OSG_NOTICE). Returns nullopt (and logs) if
// it cannot be read or does not hold a camera in the format above.
std::optional<Camera> loadCamera(const std::string& path);

// Writes `camera` as a minimal .gltf (asset, one scene, one camera node, one perspective camera)
// that loadCamera() and the Khronos glTF-Sample-Viewer read. Numbers are written with 17
// significant digits. `up` is written orthogonalized against the view direction. Returns false
// (and logs) on failure.
bool saveCamera(const std::string& path, const Camera& camera);

}
