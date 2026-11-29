#include "osgx-python.hpp"
#include "osgx/CameraActions.hpp"
#include "osgx/Core.hpp"
#include "osgx/Grid.hpp"
#include "osgx/Manipulators.hpp"
#include "osgx/Shader.hpp"
#include "osgx/Viewpoint.hpp"

#include <deque>

namespace osgx_python {

// Only the TrackballManipulator instantiation is bound for now - the only Base actually verified
// working (examples/osgx-manipulator.cpp's "actions" mode).
using TrackballActionsManipulator = osgx::ActionsManipulator<osgGA::TrackballManipulator>;

}

// osgx::ActionsManipulator<Base>::_callbacks introspection - pyx::SequenceProxy over the read
// accessors added alongside this (osgx/Manipulators.hpp's getNumUpdateCameraCallbacks()/
// getUpdateCameraCallback()), modeled directly on osg::Program's SequenceTraits (OpenSceneGraph.py's
// pyosg/osg/Program.hpp). Deliberately get/del only, no set()/append(): adding still goes through
// addUpdateCameraCallback(cb, runOnce), which needs the extra bool a homogeneous-element sequence
// can't carry.
template<>
struct pyx::SequenceTraits<osgx_python::TrackballActionsManipulator> {
	using element_type = osg::Callback;
	using value_type = element_type*;

	static value_type from_python(py::handle h) { return h.cast<value_type>(); }

	static size_t size(const osgx_python::TrackballActionsManipulator* m) {
		return m->getNumUpdateCameraCallbacks();
	}

	static element_type* get(osgx_python::TrackballActionsManipulator* m, size_t i) {
		return m->getUpdateCameraCallback(static_cast<unsigned int>(i));
	}

	static void del(osgx_python::TrackballActionsManipulator* m, size_t i) {
		m->removeUpdateCameraCallback(m->getUpdateCameraCallback(static_cast<unsigned int>(i)));
	}
};

namespace osgx_python {

namespace detail {
	using CallbacksProxy = pyx::SequenceProxy<TrackballActionsManipulator>;
	using CallbacksStorage = pyx::ProxyStorageOSG<TrackballActionsManipulator, CallbacksProxy>;
}

void bind_core(py::module_& m) {
	m.def(
		"findDataFile",
		[](
			const std::string& filename,
			const std::vector<std::string>& candidates,
			const std::string& suffix
		) {
			const std::span<const std::string> patterns(candidates);
			const auto result = suffix.empty() ?
				osgx::findDataFile(filename, patterns) :
				osgx::findDataFile(filename, patterns, suffix)
			;

			return result.empty() ? std::string{} : result.string();
		},
		"filename"_a,
		"candidates"_a=std::vector<std::string>{},
		"suffix"_a="",
		"Find filename through OSG_FILE_PATH, optionally trying each {} substitution candidate. "
		"Returns an empty string when no file is found."
	);

	auto gridSettings = py::class_<
		osgx::GridSettings,
		osg::StateAttribute,
		osg::ref_ptr<osgx::GridSettings>
	>(
		m,
		"GridSettings",
		"Live-tunable Grid rendering parameters (line width/intervals/colors/modes), stored in a "
		"std140 uniform block. Normally accessed through a Grid's own property passthroughs - construct "
		"directly only to share one GridSettings across multiple Grid instances."
	);

	gridSettings
		.def(py::init<>(), "Constructs default grid settings.")
		.def_property(
			"canvasSize", &osgx::GridSettings::getCanvasSize, &osgx::GridSettings::setCanvasSize,
			"Size of the grid's canvas in local UV space."
		)
		.def_property(
			"gridInterval", &osgx::GridSettings::getGridInterval, &osgx::GridSettings::setGridInterval,
			"Spacing between minor grid lines, in canvas units."
		)
		.def_property(
			"gridIntervalStrong",
			&osgx::GridSettings::getGridIntervalStrong,
			&osgx::GridSettings::setGridIntervalStrong,
			"Spacing between major (strong) grid lines, in canvas units."
		)
		.def_property(
			"lineWidthPx", &osgx::GridSettings::getLineWidthPx, &osgx::GridSettings::setLineWidthPx,
			"Line width in screen pixels, used when lineMode is LINE_SCREEN_PIXELS."
		)
		.def_property(
			"lineWidth", &osgx::GridSettings::getLineWidth, &osgx::GridSettings::setLineWidth,
			"Line width in grid/world units, used when lineMode is LINE_GRID_UNITS."
		)
		.def_property(
			"edgeMode", &osgx::GridSettings::getEdgeMode, &osgx::GridSettings::setEdgeMode,
			"How lines exactly on the canvas boundary are handled - see Grid.EdgeMode."
		)
		.def_property(
			"lineMode", &osgx::GridSettings::getLineMode, &osgx::GridSettings::setLineMode,
			"Whether line width is measured in screen pixels or grid/world units - see Grid.LineMode."
		)
		.def_property(
			"colorBg", &osgx::GridSettings::getColorBg, &osgx::GridSettings::setColorBg,
			"Background fill color."
		)
		.def_property(
			"colorLine", &osgx::GridSettings::getColorLine, &osgx::GridSettings::setColorLine,
			"Minor grid line color."
		)
		.def_property(
			"colorLineStrong",
			&osgx::GridSettings::getColorLineStrong,
			&osgx::GridSettings::setColorLineStrong,
			"Major (strong) grid line color."
		)
	;

	auto grid = py::class_<
		osgx::Grid,
		osg::Geometry,
		osg::ref_ptr<osgx::Grid>
	>(
		m,
		"Grid",
		"Procedurally-generated, antialiased, view-aware grid lines on a single quad. Supports "
		"crisp constant screen-pixel lines for flat overlays and grid/world-unit line widths for "
		"perspective ground planes."
	);

	py::enum_<osgx::Grid::EdgeMode>(
		grid,
		"EdgeMode",
		"Boundary-line handling for lines that fall exactly on the canvas edge."
	)
		.value("EDGE_ASIS", osgx::Grid::EDGE_ASIS)
		.value("EDGE_HIDE", osgx::Grid::EDGE_HIDE)
		.value("EDGE_NUDGE", osgx::Grid::EDGE_NUDGE)
		.export_values()
	;

	py::enum_<osgx::Grid::LineMode>(
		grid,
		"LineMode",
		"Whether lineWidth/lineWidthPx is measured in grid/world units or constant screen pixels."
	)
		.value("LINE_SCREEN_PIXELS", osgx::Grid::LINE_SCREEN_PIXELS)
		.value("LINE_GRID_UNITS", osgx::Grid::LINE_GRID_UNITS)
		.export_values()
	;

	grid
		.def(
			py::init<>(),
			"Constructs a fullscreen NDC quad (XY plane, z=0, -1..1) - pairs with orthoCamera()/"
			"createOrthoCamera()."
		)
		.def(py::init<const osg::Vec3&, const osg::Vec3&, const osg::Vec3&>(),
			"corner"_a, "width_vec"_a, "height_vec"_a,
			"Constructs a quad at `corner` spanning `width_vec`/`height_vec` - NDC for a "
			"fullscreen overlay, or world-space for a real 3D ground plane."
		)
		.def_property(
			"canvasSize", &osgx::Grid::getCanvasSize, &osgx::Grid::setCanvasSize,
			"Size of the grid's canvas in local UV space."
		)
		.def_property(
			"gridInterval", &osgx::Grid::getGridInterval, &osgx::Grid::setGridInterval,
			"Spacing between minor grid lines, in canvas units."
		)
		.def_property(
			"gridIntervalStrong",
			&osgx::Grid::getGridIntervalStrong,
			&osgx::Grid::setGridIntervalStrong,
			"Spacing between major (strong) grid lines, in canvas units."
		)
		.def_property(
			"lineWidthPx", &osgx::Grid::getLineWidthPx, &osgx::Grid::setLineWidthPx,
			"Line width in screen pixels, used when lineMode is LINE_SCREEN_PIXELS."
		)
		.def_property(
			"lineWidth", &osgx::Grid::getLineWidth, &osgx::Grid::setLineWidth,
			"Line width in grid/world units, used when lineMode is LINE_GRID_UNITS."
		)
		.def_property(
			"edgeMode", &osgx::Grid::getEdgeMode, &osgx::Grid::setEdgeMode,
			"How lines exactly on the canvas boundary are handled."
		)
		.def_property(
			"lineMode", &osgx::Grid::getLineMode, &osgx::Grid::setLineMode,
			"Whether line width is measured in screen pixels or grid/world units."
		)
		.def_property("colorBg", &osgx::Grid::getColorBg, &osgx::Grid::setColorBg, "Background fill color.")
		.def_property("colorLine", &osgx::Grid::getColorLine, &osgx::Grid::setColorLine, "Minor grid line color.")
		.def_property(
			"colorLineStrong",
			&osgx::Grid::getColorLineStrong,
			&osgx::Grid::setColorLineStrong,
			"Major (strong) grid line color."
		)
		.def_property(
			"settings",
			static_cast<osgx::GridSettings* (osgx::Grid::*)()>(&osgx::Grid::getSettings),
			&osgx::Grid::setSettings,
			"This Grid's own GridSettings; assign a shared GridSettings to have multiple Grids "
			"track the same live parameters."
		)
		.def(
			"orthoCamera", &osgx::Grid::orthoCamera,
			"Wraps this Grid in a Geode, and that Geode in an ABSOLUTE_RF, PRE_RENDER, "
			"ortho2D(-1,1,-1,1) camera - the always-drawn-first fullscreen NDC setup. The caller "
			"still needs to set the main camera's clear mask to GL_DEPTH_BUFFER_BIT-only, or its "
			"default color clear will stomp this camera's paint."
		)
		.def_static(
			"createOrthoCamera", py::overload_cast<>(&osgx::Grid::createOrthoCamera),
			"Constructs a default fullscreen Grid and immediately wraps it via orthoCamera()."
		)
		.def_static(
			"createOrthoCamera",
			py::overload_cast<const osg::Vec3&, const osg::Vec3&, const osg::Vec3&>(
				&osgx::Grid::createOrthoCamera
			),
			"corner"_a, "width_vec"_a, "height_vec"_a,
			"Constructs a Grid at `corner`/`width_vec`/`height_vec` and immediately wraps it via orthoCamera()."
		)
		.def_static(
			"createSphere",
			&osgx::Grid::createSphere,
			"radius"_a=1.0f, "slices"_a=48, "stacks"_a=24,
			"Builds a UV sphere using this Grid's own shader and uniforms; duplicated seam/pole "
			"vertices keep grid coordinates continuous except at the intentional longitude wrap."
		)
	;

	// osgx::Ortho2DManipulator / OrbitAxisManipulator / MultiCameraManipulator (osgx/Manipulators.hpp).
	// All three derive from osgGA::CameraManipulator, already registered by pyosgGA.cpp as
	// "CameraManipulator" - its node/matrix/inverseMatrix/homePosition properties and
	// home()/init()/handle() methods come along automatically via virtual dispatch, so only each
	// subclass's OWN new surface needs binding here.
	py::class_<
		osgx::Ortho2DManipulator,
		osgGA::CameraManipulator,
		osg::ref_ptr<osgx::Ortho2DManipulator>
	>(
		m,
		"Ortho2DManipulator",
		"An osgGA.CameraManipulator for orthographic 2D scenes, owning both view and projection "
		"matrices. Pan (drag), zoom (scroll), Shift+scroll pixel-nudge zoom, and Ctrl+drag 3D "
		"orbit are all supported; Space/Home resets to fit the node's bound."
	)
		.def(py::init<>(), "Constructs a manipulator with no node set; call setNode()/setCameraManipulator() before use.")
		.def_property(
			"pixelNudge",
			&osgx::Ortho2DManipulator::getPixelNudge,
			&osgx::Ortho2DManipulator::setPixelNudge,
			"Shift+scroll zoom step: how many screen pixels the visible boundary moves per click (default 8)."
		)
		.def_property(
			"wheelZoomFactor",
			&osgx::Ortho2DManipulator::getWheelZoomFactor,
			&osgx::Ortho2DManipulator::setWheelZoomFactor,
			"Geometric zoom factor applied to halfExtentY per plain-scroll wheel click (default 1.15)."
		)
		.def_property(
			"rotateSensitivity",
			&osgx::Ortho2DManipulator::getRotateSensitivity,
			&osgx::Ortho2DManipulator::setRotateSensitivity,
			"Sensitivity of Ctrl+drag 3D tilt (yaw/pitch) to mouse motion."
		)
		.def_property(
			"invertY",
			&osgx::Ortho2DManipulator::getInvertY,
			&osgx::Ortho2DManipulator::setInvertY,
			"Inverts the Y axis for Ctrl-drag 3D pitch only; plain pan is unaffected."
		)
		.def_property(
			"invertX",
			&osgx::Ortho2DManipulator::getInvertX,
			&osgx::Ortho2DManipulator::setInvertX,
			"Inverts the X axis for Ctrl-drag 3D yaw only; plain pan is unaffected."
		)
		.def_property(
			"planeNormal",
			&osgx::Ortho2DManipulator::getPlaneNormal,
			&osgx::Ortho2DManipulator::setPlaneNormal,
			"Normal of the unrotated 2D plane (default: +Z)."
		)
		.def_property(
			"screenUp",
			&osgx::Ortho2DManipulator::getScreenUp,
			&osgx::Ortho2DManipulator::setScreenUp,
			"Up direction of the unrotated 2D plane (default: +Y)."
		)
		.def_property(
			"center",
			&osgx::Ortho2DManipulator::getCenter,
			&osgx::Ortho2DManipulator::setCenter,
			"World-space focal point the view is centered on."
		)
		.def_property(
			"halfExtentY",
			&osgx::Ortho2DManipulator::getHalfExtentY,
			&osgx::Ortho2DManipulator::setHalfExtentY,
			"Half the visible world height; the actual zoom-level state, clamped by zoomLimits."
		)
		.def_property(
			"zoomLimits",
			&osgx::Ortho2DManipulator::getZoomLimits,
			[](osgx::Ortho2DManipulator& self, py::object obj) {
				auto vals = pyx::unpack_sequence<double, double>(obj);

				if(!vals) throw py::type_error(
					"Expected a (minHalfExtent, maxHalfExtent) sequence of length 2"
				);

				auto& [minH, maxH] = *vals;

				self.setZoomLimits(minH, maxH);
			},
			"(minHalfExtent, maxHalfExtent) clamp for halfExtentY."
		)
	;

	py::class_<
		osgx::OrbitAxisManipulator,
		osgGA::CameraManipulator,
		osg::ref_ptr<osgx::OrbitAxisManipulator>
	>(
		m,
		"OrbitAxisManipulator",
		"A \"turntable\" osgGA.CameraManipulator: orbits a fixed vertical guide line through the "
		"model's bounds, always looking level, dollying toward/away from that line on zoom. "
		"State is cylindrical: yaw, height (clamped to heightLimits), distance (clamped by coverageLimits)."
	)
		.def(py::init<>(), "Constructs a manipulator with no node set; call setNode()/setCameraManipulator() before use.")
		.def_property(
			"yawSensitivity",
			&osgx::OrbitAxisManipulator::getYawSensitivity,
			&osgx::OrbitAxisManipulator::setYawSensitivity,
			"Sensitivity of yaw rotation to raw pointer motion."
		)
		.def_property(
			"heightSensitivity",
			&osgx::OrbitAxisManipulator::getHeightSensitivity,
			&osgx::OrbitAxisManipulator::setHeightSensitivity,
			"Sensitivity of height changes to raw pointer motion."
		)
		.def_property(
			"wheelZoomFactor",
			&osgx::OrbitAxisManipulator::getWheelZoomFactor,
			&osgx::OrbitAxisManipulator::setWheelZoomFactor,
			"Dolly-distance factor applied per scroll wheel click."
		)
		.def_property(
			"invertY",
			&osgx::OrbitAxisManipulator::getInvertY,
			&osgx::OrbitAxisManipulator::setInvertY,
			"Inverts the pointer Y axis used for axial motion, in both the raw MOVE/DRAG path and orbitByDelta()."
		)
		.def_property(
			"upAxis",
			&osgx::OrbitAxisManipulator::getUpAxis,
			&osgx::OrbitAxisManipulator::setUpAxis,
			"Turntable up axis (default: +Z)."
		)
		.def_property(
			"homeDirection",
			&osgx::OrbitAxisManipulator::getHomeDirection,
			&osgx::OrbitAxisManipulator::setHomeDirection,
			"Horizontal camera direction at yaw == 0 (default: -Y)."
		)
		.def_property(
			"coverageLimits",
			&osgx::OrbitAxisManipulator::getCoverageLimits,
			[](osgx::OrbitAxisManipulator& self, py::object obj) {
				auto vals = pyx::unpack_sequence<double, double>(obj);

				if(!vals) throw py::type_error(
					"Expected a (minCoverage, maxCoverage) sequence of length 2"
				);

				auto& [minC, maxC] = *vals;

				self.setCoverageLimits(minC, maxC);
			},
			"(minCoverage, maxCoverage) viewport-coverage fractions at the zoom extremes."
		)
		.def_property(
			"heightLimits",
			&osgx::OrbitAxisManipulator::getHeightLimits,
			[](osgx::OrbitAxisManipulator& self, py::object obj) {
				auto vals = pyx::unpack_sequence<double, double>(obj);

				if(!vals) throw py::type_error(
					"Expected a (minHeight, maxHeight) sequence of length 2"
				);

				auto& [minHeight, maxHeight] = *vals;
				self.setHeightLimits(minHeight, maxHeight);
			},
			"(minHeight, maxHeight) world-space distances along upAxis that constrain camera height."
		)
		.def(
			"clearHeightLimits", &osgx::OrbitAxisManipulator::clearHeightLimits,
			"Removes any height clamp set via heightLimits, letting height move freely."
		)
		.def_property_readonly(
			"hasHeightLimits", &osgx::OrbitAxisManipulator::hasHeightLimits,
			"True if a height clamp is currently set."
		)
		.def_property(
			"liveOrbitEnabled",
			&osgx::OrbitAxisManipulator::isLiveOrbitEnabled,
			&osgx::OrbitAxisManipulator::setLiveOrbitEnabled,
			"Disable to drive orbit/height exclusively via orbitByDelta() (e.g. from "
			"osgx.CursorCapture) instead of raw MOVE/DRAG cursor tracking."
		)
		.def_property_readonly("yaw", &osgx::OrbitAxisManipulator::getYaw, "Current yaw angle, in radians.")
		.def_property_readonly("height", &osgx::OrbitAxisManipulator::getHeight, "Current height along upAxis.")
		.def_property_readonly("distance", &osgx::OrbitAxisManipulator::getDistance, "Current dolly distance from the guide line.")
		.def(
			"orbitByDelta",
			&osgx::OrbitAxisManipulator::orbitByDelta,
			"dx"_a,
			"dy"_a,
			"Applies a pre-computed (dx, dy) directly, in the same normalized units as "
			"GUIEventAdapter.xNormalized/yNormalized."
		)
	;

	py::enum_<osgx::LookStyle>(
		m,
		"LookStyle",
		"Shared by osgx.FirstPersonManipulator and osgx.ThirdPersonManipulator - lives at osgx "
		"module scope rather than nested under either one, since it's really owned by the "
		"C++-only template osgx::PlayerManipulator<Base> both build on (see Manipulators.hpp)."
	)
		.value("ALWAYS", osgx::LookStyle::ALWAYS)
		.value("CLICK_HOLD", osgx::LookStyle::CLICK_HOLD)
	;

	// osgx::FirstPersonManipulator / ThirdPersonManipulator (osgx/Manipulators.hpp) both build on
	// the C++-only template osgx::PlayerManipulator<Base> - lookStyle/lookButton/sensitivity/
	// invertY are duplicated across these two bindings rather than shared via a common Python
	// base, since PlayerManipulator<Base> itself can't be bound (it's a template, not a concrete
	// type) and neither leaf's OWN C++ base (osgGA::FirstPersonManipulator/
	// osgx::PlayerFollowManipulator) is registered in Python either - same situation
	// ActionsManipulator<Base> below is already in (TrackballManipulator/OrbitManipulator/
	// StandardManipulator aren't registered there either), so osgGA.CameraManipulator is as far up
	// as any of these bindings can reach.
	py::class_<
		osgx::FirstPersonManipulator,
		osgGA::CameraManipulator,
		osg::ref_ptr<osgx::FirstPersonManipulator>
	>(
		m,
		"FirstPersonManipulator",
		"WASD + mouse-look osgGA.CameraManipulator. Mouse look is driven by an internally-owned "
		"osgx.CursorCapture (hide+warp+accumulate) - no manual capture wiring needed."
	)
		.def(py::init<>(), "Constructs a manipulator with no node set; call setNode()/setCameraManipulator() before use.")
		.def_property(
			"lookStyle",
			&osgx::FirstPersonManipulator::getLookStyle,
			&osgx::FirstPersonManipulator::setLookStyle,
			"ALWAYS (default - raw mouse look, no button) or CLICK_HOLD (look only while lookButton is held)."
		)
		.def_property(
			"lookButton",
			&osgx::FirstPersonManipulator::getLookButton,
			&osgx::FirstPersonManipulator::setLookButton,
			"Which mouse button CLICK_HOLD gates look on (default RIGHT_MOUSE_BUTTON). LEFT is "
			"unconditionally reserved for a future 'interact' binding regardless of this setting."
		)
		.def_property(
			"sensitivity",
			&osgx::FirstPersonManipulator::getSensitivity,
			&osgx::FirstPersonManipulator::setSensitivity,
			"Look sensitivity multiplier."
		)
		.def_property(
			"invertY",
			&osgx::FirstPersonManipulator::getInvertY,
			&osgx::FirstPersonManipulator::setInvertY,
			"Inverts the look Y axis. Default True: moving the mouse up looks up."
		)
		.def_property(
			"moveSpeed",
			&osgx::FirstPersonManipulator::getMoveSpeed,
			&osgx::FirstPersonManipulator::setMoveSpeed,
			"WASD movement speed, in world units per second (default 4.0)."
		)
	;

	py::class_<
		osgx::ThirdPersonManipulator,
		osgGA::CameraManipulator,
		osg::ref_ptr<osgx::ThirdPersonManipulator>
	>(
		m,
		"ThirdPersonManipulator",
		"Turntable-follow osgGA.CameraManipulator orbiting trackNode at a configurable distance, "
		"always looking at it and azimuth-locked to its facing (fixed behavior - not exposed as a "
		"setting, see osgx::PlayerFollowManipulator in Manipulators.hpp). Left-drag orbit is "
		"driven by an internally-owned osgx.CursorCapture while held - no manual capture wiring "
		"needed. No WASD - osgx::PlayerFollowManipulator has no equivalent to moveForward()/"
		"moveRight() for this to drive."
	)
		.def(py::init<>(), "Constructs a manipulator with no node set; call trackNode before use.")
		.def_property(
			"trackNode",
			&osgx::ThirdPersonManipulator::getTrackNode,
			&osgx::ThirdPersonManipulator::setTrackNode,
			"The node the camera orbits and keeps azimuth-locked to."
		)
		.def_property(
			"lookStyle",
			&osgx::ThirdPersonManipulator::getLookStyle,
			&osgx::ThirdPersonManipulator::setLookStyle,
			"ALWAYS (raw mouse look, no button) or CLICK_HOLD (default here - look only while "
			"lookButton is held)."
		)
		.def_property(
			"lookButton",
			&osgx::ThirdPersonManipulator::getLookButton,
			&osgx::ThirdPersonManipulator::setLookButton,
			"Which mouse button gates orbit/look (default LEFT_MOUSE_BUTTON, "
			"PlayerFollowManipulator's own native - and only - rotate button)."
		)
		.def_property(
			"sensitivity",
			&osgx::ThirdPersonManipulator::getSensitivity,
			&osgx::ThirdPersonManipulator::setSensitivity,
			"Look sensitivity multiplier."
		)
		.def_property(
			"invertY",
			&osgx::ThirdPersonManipulator::getInvertY,
			&osgx::ThirdPersonManipulator::setInvertY,
			"Inverts the look Y axis. Default True: moving the mouse up looks up."
		)
	;

	// osgx::PlayerMovementHandler (osgx/Manipulators.hpp) - NOT a CameraManipulator, a plain
	// GUIEventHandler that mutates a tracked osg::MatrixTransform directly. Pairs with
	// ThirdPersonManipulator.trackNode above (same target node on both sides).
	py::class_<
		osgx::PlayerMovementHandler,
		osgGA::GUIEventHandler,
		osg::ref_ptr<osgx::PlayerMovementHandler>
	>(
		m,
		"PlayerMovementHandler",
		"TANK-style WASD GUIEventHandler that drives a tracked osg.MatrixTransform directly - W/S "
		"translate along the target's own current facing, A/D rotate it in place. Pairs naturally "
		"with ThirdPersonManipulator.trackNode, which just follows wherever the target turns."
	)
		.def(
			py::init<osg::MatrixTransform*>(), py::arg("target")=nullptr,
			"Constructs the handler, optionally setting target immediately (same as calling "
			"setTarget() right after)."
		)
		.def_property(
			"target",
			&osgx::PlayerMovementHandler::getTarget,
			&osgx::PlayerMovementHandler::setTarget,
			"The osg.MatrixTransform this handler owns and mutates. Setting it snaps the internal "
			"position from the target's current matrix translation and resets heading to 0 (facing "
			"+Y) - it does not recover an existing heading from an arbitrary incoming matrix."
		)
		.def_property(
			"moveSpeed",
			&osgx::PlayerMovementHandler::getMoveSpeed,
			&osgx::PlayerMovementHandler::setMoveSpeed,
			"W/S movement speed, in world units per second (default 2.0)."
		)
		.def_property(
			"turnSpeed",
			&osgx::PlayerMovementHandler::getTurnSpeed,
			&osgx::PlayerMovementHandler::setTurnSpeed,
			"A/D turn speed, in degrees per second (default 90.0)."
		)
		.def_property_readonly(
			"movingForward",
			&osgx::PlayerMovementHandler::isMovingForward,
			"Whether W is currently held, independent of S/A/D."
		)
	;

	py::class_<
		osgx::MultiCameraManipulator,
		osgGA::CameraManipulator,
		osg::ref_ptr<osgx::MultiCameraManipulator>
	>(
		m,
		"MultiCameraManipulator",
		"A composite manipulator routing input to one active target (name, manipulator, optional "
		"dedicated camera/scene, optional setActive callback), with a key toggling between them."
	)
		.def(py::init<>(), "Constructs a manipulator with no targets; call addTarget() before use.")
		.def_property(
			"toggleKey",
			&osgx::MultiCameraManipulator::getToggleKey,
			&osgx::MultiCameraManipulator::setToggleKey,
			"Key that cycles to the next target (default 'x')."
		)
		.def_property_readonly("activeIndex", &osgx::MultiCameraManipulator::getActiveIndex, "Index of the currently active target.")
		.def_property_readonly("numTargets", &osgx::MultiCameraManipulator::getNumTargets, "Number of registered targets.")
		.def(
			"addTarget",
			&osgx::MultiCameraManipulator::addTarget,
			"name"_a,
			"manipulator"_a,
			"camera"_a=nullptr,
			"scene"_a=nullptr,
			"setActive"_a=std::function<void(bool)>(),
			"Registers a new target: `manipulator` handles input while it is active. Optional "
			"`camera`/`scene` swap in a dedicated rendered camera/scene graph, and `setActive(bool)` "
			"-- if given - is called on activation and deactivation."
		)
		.def("activate", &osgx::MultiCameraManipulator::activate, "index"_a, "Activates the target at `index`.")
		.def("next", &osgx::MultiCameraManipulator::next, "Activates the next target, wrapping around.")
	;

	// osgx::ActionsManipulator<Base> (osgx/Manipulators.hpp) - parameterized-base mixin (NOT CRTP -
	// see the header's own class comment for the distinction) merging one-shot/persistent "camera
	// action" callbacks onto a SINGLE real manipulator instance (as opposed to wrapping/replacing
	// it, see the header's own class comment for why that distinction mattered).
	// Only the TrackballManipulator instantiation is bound for now - the only Base actually
	// verified working (examples/osgx-manipulator.cpp's "actions" mode) - exposed as plain
	// "ActionsManipulator" to match osgx::ActionsManipulator<>'s own default Base directly.
	auto actionsManipulator = py::class_<
		TrackballActionsManipulator,
		osgGA::CameraManipulator,
		osg::ref_ptr<TrackballActionsManipulator>
	>(
		m,
		"ActionsManipulator",
		"osgGA.TrackballManipulator with one-shot/persistent \"camera action\" callbacks (flyTo, "
		"shake, or any custom osg.Callback) mergeable onto the SAME manipulator instance, rather "
		"than wrapping or replacing it."
	)
		.def(py::init<>(), "Constructs a TrackballManipulator-based manipulator with no camera actions attached.")
		.def(
			"addUpdateCameraCallback",
			&TrackballActionsManipulator::addUpdateCameraCallback,
			"callback"_a,
			"runOnce"_a=false,
			"Attaches an osg::Callback, run(this, camera) every updateCamera(); runOnce=True "
			"auto-removes it once its run() returns False."
		)
		.def(
			"removeUpdateCameraCallback",
			&TrackballActionsManipulator::removeUpdateCameraCallback,
			"callback"_a,
			"Detaches a previously attached update-camera callback."
		)
		.def_property_readonly(
			"currentTime",
			&TrackballActionsManipulator::currentTime,
			"FRAME-event time, cached each frame - what attached actions read for their own timing."
		)
		.def(
			"flyTo",
			[](
				TrackballActionsManipulator& self,
				osg::Vec3d eye,
				osg::Vec3d center,
				osg::Vec3d up,
				double duration,
				std::function<float(float)> ease,
				osgAnimation::Motion::TimeBehaviour tb
			) {
				self.addUpdateCameraCallback(
					new osgx::FlyToCallback({eye, center, up}, duration, std::move(ease), tb),
					true
				);
			},
			"eye"_a,
			"center"_a,
			"up"_a=osg::Vec3d(0.0, 0.0, 1.0),
			"duration"_a,
			"ease"_a=std::function<float(float)>(osgx::defaultEase),
			"tb"_a=osgAnimation::Motion::CLAMP,
			"Convenience wrapper: adds a one-shot FlyToCallback. `ease` is any (float) -> float "
			"callable - pass one of OpenSceneGraph's osgAnimation module's curves "
			"(osgAnimation.inOutCubic, .outBounce, .outElastic, ...) or your own. `tb` is any "
			"osgAnimation.Motion.TimeBehaviour - CLAMP (default) arrives once and stays parked; "
			"LOOP repeats forever (use FlyToCallback directly for a multi-waypoint patrol/loop)."
		)
		.def(
			"shake",
			[](
				TrackballActionsManipulator& self,
				double intensity,
				double duration,
				osgAnimation::Motion::TimeBehaviour tb
			) {
				self.addUpdateCameraCallback(new osgx::ShakeCallback(intensity, duration, tb), true);
			},
			"intensity"_a,
			"duration"_a,
			"tb"_a=osgAnimation::Motion::CLAMP,
			"Convenience wrapper: adds a one-shot ShakeCallback. `tb`=LOOP gives a persistent "
			"repeating rumble instead of a one-shot decay."
		)
	;

	// .callbacks - read-only introspection of what's currently attached (see the
	// pyx::SequenceTraits<TrackballActionsManipulator> specialization above this function).
	pyx::bind_proxy_property<detail::CallbacksProxy, TrackballActionsManipulator, detail::CallbacksStorage>(
		actionsManipulator, "_Callbacks", "callbacks",
		"Read-only introspection of the update-camera callbacks currently attached, as a real Python list."
	);

	py::class_<osgx::Viewpoint>(
		m,
		"Viewpoint",
		"An (eye, center, up) camera pose: FlyToCallback's target/waypoints, osgx.gltf.Camera's "
		"pose, and CameraManipulator.setHomePosition()'s arguments. A view matrix does not hold "
		"the distance to `center` (an orbit manipulator's pivot); withPivot() sets it."
	)
		.def(py::init([](osg::Vec3d eye, osg::Vec3d center, osg::Vec3d up) {
			return osgx::Viewpoint{eye, center, up};
		}), "eye"_a, "center"_a, "up"_a=osg::Vec3d(0.0, 0.0, 1.0), "Constructs a Viewpoint; `up` defaults to +Z.")
		.def_readwrite("eye", &osgx::Viewpoint::eye, "Eye (camera) position.")
		.def_readwrite("center", &osgx::Viewpoint::center, "Look-at target position.")
		.def_readwrite("up", &osgx::Viewpoint::up, "Up vector.")
		.def("getViewMatrix", &osgx::Viewpoint::getViewMatrix, "The view matrix looking from eye at center.")
		.def_static(
			"fromViewMatrix",
			&osgx::Viewpoint::fromViewMatrix,
			"view"_a,
			"distance"_a=1.0,
			"The pose `view` encodes, with center `distance` along the view direction. `up` is the "
			"view's own up axis (orthogonal to the view direction)."
		)
		.def(
			"withPivot",
			&osgx::Viewpoint::withPivot,
			"pivot"_a,
			"The same eye, direction and up, with center moved along the view ray to the point "
			"nearest `pivot`. Unchanged if that point is not in front of the eye, or if "
			"center == eye."
		)
		.def("__repr__", [](const osgx::Viewpoint& v) {
			return "Viewpoint(eye=" + std::string(py::str(py::cast(v.eye))) +
				", center=" + std::string(py::str(py::cast(v.center))) +
				", up=" + std::string(py::str(py::cast(v.up))) + ")";
		})
	;

	// osg::Callback itself is registered by pyosg (OpenSceneGraph.py/pyosg/osg/NodeCallback.cpp),
	// imported before this runs (see osgx.cpp) - FlyToCallback/ShakeCallback derive from it
	// directly (not osg::NodeCallback), matching the (manipulator, camera) object/data pair
	// ActionsManipulator<Base>::updateCamera() passes to run(), which osg::NodeCallback's
	// operator()(Node*, NodeVisitor*) convenience doesn't fit.
	py::class_<
		osgx::FlyToCallback,
		osg::Callback,
		osg::ref_ptr<osgx::FlyToCallback>
	>(
		m,
		"FlyToCallback",
		"A one-shot or multi-waypoint camera fly-to animation, driven by a real osgAnimation "
		"Motion/CompositeMotion. Attach via ActionsManipulator.flyTo() for the single-target case, "
		"or construct directly (the multi-waypoint constructor) for a scripted patrol/loop."
	)
		.def(
			py::init<
				const osgx::Viewpoint&,
				double,
				std::function<float(float)>,
				osgAnimation::Motion::TimeBehaviour
			>(),
			"target"_a,
			"duration"_a,
			"ease"_a=std::function<float(float)>(osgx::defaultEase),
			"tb"_a=osgAnimation::Motion::CLAMP
		)
		.def(
			py::init<
				std::vector<osgx::Viewpoint>,
				std::vector<double>,
				std::function<float(float)>,
				osgAnimation::Motion::TimeBehaviour
			>(),
			"waypoints"_a,
			"durations"_a,
			"ease"_a=std::function<float(float)>(osgx::defaultEase),
			"tb"_a=osgAnimation::Motion::CLAMP,
			"Multi-waypoint constructor: waypoints.size() == durations.size(), leg i flies from "
			"waypoints[i - 1] (or the camera's current pose, for i == 0) to waypoints[i]. tb=LOOP "
			"repeats the whole path forever - for a smooth ping-pong, author waypoints so the last "
			"and first points coincide or are close (e.g. waypoints=[B, A])."
		)
	;

	py::class_<
		osgx::ShakeCallback,
		osg::Callback,
		osg::ref_ptr<osgx::ShakeCallback>
	>(
		m,
		"ShakeCallback",
		"A camera shake/rumble effect layered on top of the manipulator's own view, driven by a "
		"real osgAnimation Motion. Attach via ActionsManipulator.shake() or directly via "
		"addUpdateCameraCallback()."
	)
		.def(
			py::init<double, double, osgAnimation::Motion::TimeBehaviour>(),
			"intensity"_a, "duration"_a, "tb"_a=osgAnimation::Motion::CLAMP,
			"Constructs a shake of `intensity` decaying over `duration` seconds. tb=LOOP gives a "
			"persistent repeating rumble instead of a one-shot decay."
		)
	;

	// osgx::pbr / osgx::ibl - ported from the STATIC path of pyosg-lighting/09-ibl.py and
	// already proven in osgSlug's osgslug-pbr-ibl.cpp; the goal is for Python demos to reuse
	// this toolkit (GLSL snippets + resolveShaderLibs() + the cubemap/BRDF-LUT/SH9 host-side
	// helpers) instead of re-deriving the shader-buffer plumbing from scratch each time.
	m.def(
		"resolveShaderLibs",
		&osgx::resolveShaderLibs,
		"src"_a,
		"Expand registered '#pragma osgx::...' lines into their GLSL source."
	);

	// The C++ registry keeps string_views into the caller's storage (static constants in C++), so
	// the Python strings are copied into a deque: its elements never move and live for the rest of
	// the process, like the registry itself.
	m.def(
		"registerShaderLibs",
		[](
			const std::string& namespaceName,
			const std::vector<std::tuple<std::string, std::string, std::string>>& libs
		) {
			static std::deque<std::string> storage;

			std::vector<osgx::ShaderLib> entries;

			entries.reserve(libs.size());

			for(const auto& [name, glslName, source] : libs) entries.push_back({
				storage.emplace_back(name),
				storage.emplace_back(glslName),
				storage.emplace_back(source)
			});

			osgx::registerShaderLibs(namespaceName, entries);
		},
		"namespace"_a,
		"libs"_a,
		"Register a shader-library catalog: `libs` is a list of (name, glslName, source) tuples, "
		"expanded by '#pragma <namespace> <name>[,<name>...]' in resolveShaderLibs(). Re-registering "
		"an identical library is a no-op; a different one under the same name raises."
	);

	m.def(
		"cachedShader",
		&osgx::cachedShader,
		"type"_a,
		"src"_a,
		"tag"_a="",
		"Return the process-wide cached osg.Shader for this (type, tag, source) triple. Repeated "
		"calls with identical arguments return the same shader object, allowing OSG to reuse its "
		"compiled per-context shader. `tag` is an independent sharing group, not an opt-out."
	);

	m.def(
		"cachedProgram",
		[](const std::string& name, const std::vector<py::tuple>& shaders, const std::string& tag) {
			std::vector<osgx::ProgramShader> specs;

			specs.reserve(shaders.size());

			for(const auto& shader : shaders) {
				if(shader.size() != 2 && shader.size() != 3) {
					throw py::value_error(
						"cachedProgram: each shader must be a (type, src) or (type, src, typeName) tuple"
					);
				}

				osgx::ProgramShader spec{shader[0].cast<osg::Shader::Type>(), shader[1].cast<std::string>()};

				if(shader.size() == 3) spec.typeName = shader[2].cast<std::string>();

				specs.push_back(std::move(spec));
			}

			return osgx::cachedProgram(name, specs, tag);
		},
		"name"_a,
		"shaders"_a,
		"tag"_a="",
		"Return the process-wide cached osg.Program for (name, tag, shaders), building (and "
		"linking) a new one only the first time this combination is requested. `shaders` is a list "
		"of (type, src) or (type, src, typeName) tuples - typeName defaults from type, with a numeric "
		"suffix for a second shader of the same type. Every osg.StateSet that installs the result "
		"shares the SAME Program - call osgx.detachProgram() first to edit one instance privately."
	);

	m.def(
		"detachProgram",
		&osgx::detachProgram,
		"stateSet"_a,
		"Replace `stateSet`'s Program attribute (if any) with a private deep copy - cloning every "
		"attached Shader too - at the same ON/OVERRIDE/PROTECTED value, and return it; None if "
		"`stateSet` carries no Program. The escape hatch for editing one instance of a "
		"cachedProgram()-shared Program without touching every other instance sharing it."
	);

	// Shader-object substitution hook slots, the counterpart to resolveShaderLibs()' text
	// splicing above - see osgx::applyHooks() (Shader.hpp) and PBRScene.create()'s "hooks"
	// parameter. Every HookList-accepting binding goes through pyx::unpack_one_or_many<T>()
	// (pybind11x.hpp), so a HookList is `{osgx.Hook.Tonemap: shader, ...}` in Python (preferred -
	// a dict rules out two shaders for the same slot by construction), `[(osgx.Hook.Tonemap,
	// shader), ...]`, or a single bare `(osgx.Hook.Tonemap, shader)` pair; no separate binding is
	// needed for HookList itself, pybind11's stl.h vector/pair casters cover the list/pair shapes
	// once osgx.Hook is bound below.
	py::enum_<osgx::Hook>(
		m,
		"Hook",
		"Shader-object substitution slots (see resolveShaderLibs()/applyHooks() and "
		"PBRScene.create()'s `hooks` parameter). Each hook REPLACES its default shader object "
		"entirely - GLSL permits one body per function, so attaching a second definition "
		"alongside the built-in is a link error, not an override. Tonemap replaces "
		"osgx_Tonemap(); Skinning replaces osgx_ApplySkin(); DirectLighting replaces "
		"osgx_DirectLighting(); DeferredLighting replaces the entire fullscreen deferred-lighting "
		"shader; ShadowFactor replaces osgx_ShadowFactorForLight() - see osgx.ShadowSet, which "
		"owns the real override for this slot (PBRScene.Options.shadowSet/"
		"PBRLightingPass.Options.shadowSet are the common-case way to set it)."
	)
		.value("Tonemap", osgx::Hook::Tonemap)
		.value("Skinning", osgx::Hook::Skinning)
		.value("DeferredLighting", osgx::Hook::DeferredLighting)
		.value("DirectLighting", osgx::Hook::DirectLighting)
		.value("ShadowFactor", osgx::Hook::ShadowFactor)
	;
}

}
