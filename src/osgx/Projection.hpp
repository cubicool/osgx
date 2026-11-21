#pragma once

#include "Core.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Callback>
#include <osg/Camera>
#include <osg/Plane>
#include <osg/Uniform>
#include <osg/Vec2>
#include <osg/Vec3>
#include <osg/Viewport>

OSGX_ENABLE_WARNINGS

#include <mutex>
#include <string>

namespace osgx {

// ================================================================================================
// CPU-side screen/world projection helpers - the C++ twin of the shared GLSL osgx_Unproject()
// below (#pragma osgx::projection UNPROJECT), and a general primitive for cursor/screen-driven
// world-space interaction (a mouse-dragged gizmo, a ground-plane pick, a HUD element following a
// 3D point, etc.) - not cursor-specific itself despite the motivating use case; nothing here
// touches osgx::CursorState/CursorCallback.
//
// Motivated by osgSlug's pyosgslug-cone-widget.py prototype, whose own make_unprojector()/
// ndc_from_event() reconstructed a camera basis from fovy/aspect by hand - a workaround only
// needed because the Python bindings there have no bound vec*matrix operator. The C++ side
// inverts view*projection directly instead, the same math examples/osgx-grid.cpp's and
// examples/osgx-turntable.cpp's own GLSL unproject() already did on the GPU (identically
// duplicated between the two files until this header existed) - and unlike fovy/aspect
// reconstruction, this also works for orthographic projections.
// ================================================================================================

// Window/event coordinates -> NDC ([-1, 1]^2, Y-up - OSG/GL's own convention), given `viewport`'s
// own rect. (x, y) must be in the SAME absolute space as GUIEventAdapter::getX()/getY() - if the
// 3D viewport doesn't start at the window's own (0, 0) (e.g. part of the window is a docked UI
// panel), subtract that origin first, the same correction PickReadback::setWindowOrigin() already
// solved for pick sub-frustums (see Picking.hpp). yIncreasingDownwards must match the SAME event's
// own GUIEventAdapter::getMouseYOrientation() (Y_INCREASING_DOWNWARDS) - real per-platform/
// per-event state, not something safe to default, so this takes it explicitly rather than guessing.
osg::Vec2d windowToNDC(
	const osg::Viewport* viewport, double x, double y, bool yIncreasingDownwards
);

// A world-space ray: origin + t*direction, t >= 0. direction is unit length.
struct Ray {
	osg::Vec3d origin;
	osg::Vec3d direction;
};

// Casts a world-space ray from `camera` through NDC point (ndcX, ndcY) (Y-up, [-1, 1]^2 - see
// windowToNDC() above), via inverse(view*projection) evaluated at the near and far planes - the
// exact CPU-side twin of the shared GLSL osgx_Unproject() below. Works for orthographic cameras
// too, unlike reconstructing a basis from fovy/aspect (which only has meaning for a symmetric
// perspective frustum).
Ray unprojectRay(const osg::Camera* camera, double ndcX, double ndcY);

// Ray/plane intersection: solves ray.origin + t*ray.direction for the point where `plane`'s own
// equation is zero. `plane` must be normalized (a^2+b^2+c^2=1) - see osg::Plane::distance()'s own
// precondition, which this reuses directly rather than re-deriving the plane equation by hand.
// Returns false for a ray parallel to the plane, or a hit behind the ray's origin (t < 0).
bool intersectRayPlane(const Ray& ray, const osg::Plane& plane, osg::Vec3d& outPoint);

// One-call glue: window/event coordinates -> world-space point on `plane`, combining
// windowToNDC() + unprojectRay() + intersectRayPlane(). This is exactly what
// pyosgslug-cone-widget.py's make_unprojector() + ndc_from_event() + its own z=0-plane solve did
// by hand, per MOVE event, in the prototype that motivated this file.
bool unprojectToPlane(
	const osg::Camera* camera,
	const osg::Viewport* viewport,
	double x, double y,
	bool yIncreasingDownwards,
	const osg::Plane& plane,
	osg::Vec3d& outPoint
);

// Single-point unproject at an explicit depth: the CPU-side twin of the shared GLSL
// `osgx_Unproject(vec2 ndc, float depth)` below, mirroring its signature exactly (unlike
// unprojectRay(), which only ever exposes the near/far pair together). Motivated by the
// osgx-aoe example's Mode 2 (decal on an arbitrary model surface via osgx::GBuffer): approach
// (a) there reads a single depth-buffer sample back to the CPU at the
// cursor's pixel and needs to turn that (screen x/y, depth) triple into a world-space point,
// which is exactly this call - no plane, no ray, just the one point.
osg::Vec3d unprojectPoint(const osg::Camera* camera, double ndcX, double ndcY, double ndcDepth);

// The same, through explicit view/projection matrices - e.g. a camera's getViewMatrix() and the
// DepthProjectionCallback::getProjectionMatrix() its depth was actually written with.
osg::Vec3d unprojectPoint(
	const osg::Matrixd& view,
	const osg::Matrixd& projection,
	double ndcX,
	double ndcY,
	double ndcDepth
);

// Records the projection matrix a camera actually draws with into two FLOAT_MAT4 uniforms, for a
// later pass that samples that camera's depth: `name` (the projection) and `name` + "Inverse".
// Install it as the depth-producing camera's post-draw callback. OSG clamps each camera's near/far
// privately during cull, so neither that camera's getProjectionMatrix() nor OSG's automatic
// osg_ProjectionMatrix in the consuming pass (its own camera's) is the matrix the depth was
// written with; the matrix osg::State holds right after the producing camera draws is. The
// consuming pass adds getProjection()/getProjectionInverse() to its StateSet and passes them to
// osgx_LinearizeDepth()/osgx_ViewPositionFromDepth() below.
class DepthProjectionCallback: public osg::Camera::DrawCallback {
public:
	explicit DepthProjectionCallback(const std::string& name="osgx_depthProjection");

	osg::Uniform* getProjection() const;
	osg::Uniform* getProjectionInverse() const;

	// The most recently captured projection, for CPU-side use (e.g. unprojectPoint() on a depth
	// value read back from the same camera). Identity until the camera first draws. Thread-safe.
	osg::Matrixd getProjectionMatrix() const;

	void operator()(osg::RenderInfo& renderInfo) const override;

protected:
	~DepthProjectionCallback() override = default;

private:
	osg::ref_ptr<osg::Uniform> _projection;
	osg::ref_ptr<osg::Uniform> _projectionInverse;
	mutable osg::Matrixd _projectionMatrix;
	mutable std::mutex _mutex;
};

// Records the view matrix a camera actually renders with into two FLOAT_MAT4 uniforms, for a later
// pass that reads view-space data the camera wrote (a G-buffer's normals/positions): `name` (world
// -> that camera's view space) and `name` + "Inverse". Install it as the producing camera's cull
// callback. CullVisitor::apply(Camera&) pushes the camera's modelview before running its cull
// callback, so the top of the modelview stack there is the camera's effective view: its own view
// matrix combined, per its reference frame, with the enclosing view and any transforms above it.
// On a non-camera node it is the modelview in effect at that node. The view is final before cull
// starts (unlike the projection - see DepthProjectionCallback), so capturing it during cull always
// yields the frame being drawn.
//
// The uniforms are written on the cull thread and read on the draw thread: under
// DrawThreadPerContext the consuming pass's StateSet must be DYNAMIC. They are shared, so with
// several views culling the same camera (stereo, slaves) the last cull wins; per-view values would
// need a per-cull StateSet pushed with cv->pushStateSet() instead.
class ViewMatrixCallback: public osg::NodeCallback {
public:
	explicit ViewMatrixCallback(const std::string& name="osgx_viewMatrix");

	osg::Uniform* getView() const;
	osg::Uniform* getViewInverse() const;

	// The most recently captured view, for CPU-side use. Identity until the first cull.
	// Thread-safe.
	osg::Matrixd getViewMatrix() const;

	void operator()(osg::Node* node, osg::NodeVisitor* nv) override;

protected:
	~ViewMatrixCallback() override = default;

private:
	osg::ref_ptr<osg::Uniform> _view;
	osg::ref_ptr<osg::Uniform> _viewInverse;
	osg::Matrixd _viewMatrix;
	mutable std::mutex _mutex;
};

// The `#pragma osgx::projection` catalog (UNPROJECT, DEPTH, VIEW_POSITION) is registered by
// osgx::Library and expanded by resolveShaderLibs() (Shader.hpp).
//
// UNPROJECT publishes `vec3 osgx_Unproject(vec2 ndc, float depth)`, matching this file's own
// unprojectRay() math exactly (inverse(osg_ProjectionMatrix) * ndc, then osg_ViewMatrixInverse),
// extracted from the identical, previously-duplicated GLSL function in examples/osgx-grid.cpp
// and examples/osgx-turntable.cpp.
//
// DEPTH publishes `float osgx_LinearizeDepth(float depth, mat4 projectionMatrix)` -
// depth-buffer sample -> distance from the camera along the view axis, deriving near/far
// implicitly from projectionMatrix's own [2][2]/[3][2] entries rather than needing a separate
// znear/zfar uniform PAIR the caller must decompose by hand (osg::Matrixd::getPerspective())
// and keep in sync - extracted from OpenSceneGraph.py/examples/pyosg-rtt.py's and
// pyosg-mrt.py's own identical, previously-duplicated `linearizeDepth(d, near, far)`.
//
// VIEW_POSITION publishes `vec3 osgx_ViewPositionFromDepth(vec2 uv, float depth,
// mat4 inverseProjection)` - a [0, 1] texture coordinate plus its raw depth-buffer sample ->
// view-space position, through the inverse of the projection that wrote the depth (e.g.
// DepthProjectionCallback::getProjectionInverse()).
//
// projectionMatrix is a REQUIRED parameter, deliberately not read ambiently from OSG's own
// automatic `osg_ProjectionMatrix` uniform the way osgx_Unproject() above does: that ambient
// value is only ever the CURRENTLY DRAWING camera's own projection, which is correct when
// linearizing depth inline in the same pass that produced it, but silently WRONG the moment the
// depth sample came from a DIFFERENT camera - exactly pyosg-rtt.py/pyosg-mrt.py's own real
// shape (a G-buffer geometry pass's real perspective projection, sampled later by a separate
// ABSOLUTE_RF composite/HUD pass whose own osg_ProjectionMatrix is identity, not the G-buffer
// camera's). DepthProjectionCallback above supplies the producing camera's matrix.

}
