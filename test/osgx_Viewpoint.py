import pytest

import osgx

from OpenSceneGraph import *

def assert_vec_close(a, b, tolerance=1e-9):
	assert all(abs(a[i] - b[i]) < tolerance for i in range(3)), f"{a} != {b}"

def assert_matrix_close(a, b, tolerance=1e-9):
	for r in range(4):
		for c in range(4):
			assert abs(a[r, c] - b[r, c]) < tolerance, f"[{r}, {c}]: {a} != {b}"

def test_defaults_and_fields():
	v = osgx.Viewpoint(osg.Vec3d(1, 2, 3), osg.Vec3d(4, 5, 6))

	assert v.eye == osg.Vec3d(1, 2, 3)
	assert v.center == osg.Vec3d(4, 5, 6)
	assert v.up == osg.Vec3d(0, 0, 1)

def test_get_view_matrix_is_look_at():
	eye, center, up = osg.Vec3d(3, -8, 2), osg.Vec3d(0, 0, 1), osg.Vec3d(0, 0, 1)
	v = osgx.Viewpoint(eye, center, up)

	assert_matrix_close(v.getViewMatrix(), osg.Matrixd.lookAt(eye, center, up))

def test_from_view_matrix_round_trip():
	eye, center = osg.Vec3d(3, -8, 2), osg.Vec3d(0, 0, 1)
	view = osg.Matrixd.lookAt(eye, center, osg.Vec3d(0, 0, 1))
	distance = (center - eye).length()

	v = osgx.Viewpoint.fromViewMatrix(view, distance)

	assert_vec_close(v.eye, eye)
	assert_vec_close(v.center, center)

	# up comes back as the view's own up axis: unit length, orthogonal to the view direction.
	assert abs(v.up.length() - 1.0) < 1e-9
	assert abs(v.up.dot(v.center - v.eye)) < 1e-9

	# Same matrix either way.
	assert_matrix_close(v.getViewMatrix(), view)

def test_from_view_matrix_default_distance_is_one():
	view = osg.Matrixd.lookAt(osg.Vec3d(0, -5, 0), osg.Vec3d(0, 0, 0), osg.Vec3d(0, 0, 1))

	v = osgx.Viewpoint.fromViewMatrix(view)

	assert_vec_close(v.center, osg.Vec3d(0, -4, 0))

def test_with_pivot_moves_center_along_the_view_ray():
	# Looking down +Y from y=-10, center only 1 unit ahead (as a glTF camera would give).
	v = osgx.Viewpoint(osg.Vec3d(0, -10, 0), osg.Vec3d(0, -9, 0))

	# The pivot is off the ray: center becomes the nearest point ON the ray.
	p = v.withPivot(osg.Vec3d(2, 0, 3))

	assert_vec_close(p.eye, v.eye)
	assert_vec_close(p.center, osg.Vec3d(0, 0, 0))
	assert_vec_close(p.up, v.up)

	# Direction unchanged, so the view matrix is unchanged.
	assert_matrix_close(p.getViewMatrix(), v.getViewMatrix())

def test_with_pivot_ignores_points_behind_or_degenerate():
	v = osgx.Viewpoint(osg.Vec3d(0, -10, 0), osg.Vec3d(0, -9, 0))

	behind = v.withPivot(osg.Vec3d(0, -20, 0))

	assert_vec_close(behind.center, v.center)

	degenerate = osgx.Viewpoint(osg.Vec3d(1, 1, 1), osg.Vec3d(1, 1, 1)).withPivot(osg.Vec3d(0, 0, 0))

	assert_vec_close(degenerate.center, osg.Vec3d(1, 1, 1))

def test_fly_to_callback_still_accepts_viewpoints():
	target = osgx.Viewpoint(osg.Vec3d(0, -10, 0), osg.Vec3d(0, 0, 0))

	assert isinstance(osgx.FlyToCallback(target, 1.0), osg.Callback)
