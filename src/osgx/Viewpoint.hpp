#pragma once

#include "Core.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Matrixd>
#include <osg/Vec3d>

OSGX_ENABLE_WARNINGS

namespace osgx {

// An (eye, center, up) camera pose: FlyToCallback's targets/waypoints (CameraActions.hpp),
// osgx::gltf::Camera's pose, and osgGA::CameraManipulator::setHomePosition()'s arguments.
//
// A view matrix holds eye and orientation but not the distance to `center`, which an orbit-style
// manipulator (osgGA::OrbitManipulator, TrackballManipulator) uses as its pivot. A pose recovered
// from a matrix (fromViewMatrix(), a glTF camera) gets an arbitrary center; withPivot() moves it
// to a meaningful point.
struct Viewpoint {
	osg::Vec3d eye;
	osg::Vec3d center;
	osg::Vec3d up{0.0, 0.0, 1.0};

	osg::Matrixd getViewMatrix() const {
		return osg::Matrixd::lookAt(eye, center, up);
	}

	// The pose `view` encodes, with center `distance` along the view direction. `up` is the
	// view's own up axis (orthogonal to the view direction), not necessarily the up vector the
	// matrix was built from.
	static Viewpoint fromViewMatrix(const osg::Matrixd& view, double distance=1.0) {
		Viewpoint result;

		view.getLookAt(result.eye, result.center, result.up, distance);

		return result;
	}

	// The same eye, direction and up, with center moved along the view ray to the point nearest
	// `pivot`. Unchanged if that point is not in front of the eye, or if center == eye.
	Viewpoint withPivot(const osg::Vec3d& pivot) const {
		osg::Vec3d direction = center - eye;

		if(direction.normalize() == 0.0) return *this;

		const double distance = (pivot - eye) * direction;

		if(distance <= 0.0) return *this;

		return {eye, eye + direction * distance, up};
	}
};

}
