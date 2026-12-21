import json
import math

import pytest

import osgx

from OpenSceneGraph import *

if not hasattr(osgx, "gltf"):
	pytest.skip("osgx built without OSGX_BUILD_GLTF", allow_module_level=True)

def assert_vec_close(a, b, tolerance=1e-12):
	assert all(abs(a[i] - b[i]) < tolerance for i in range(3)), f"{a} != {b}"

def assert_matrix_close(a, b, tolerance=1e-12):
	for r in range(4):
		for c in range(4):
			assert abs(a[r, c] - b[r, c]) < tolerance, f"[{r}, {c}]: {a} != {b}"

def write_gltf(path, node, camera):
	document = {
		"asset": {"version": "2.0"},
		"scene": 0,
		"scenes": [{"nodes": [0]}],
		"nodes": [node],
		"cameras": [camera],
	}

	path.write_text(json.dumps(document))

	return str(path)

PERSPECTIVE = {
	"type": "perspective",
	"perspective": {"yfov": math.radians(40.0), "aspectRatio": 1.5, "znear": 0.1, "zfar": 100.0},
}

# Camera-to-world, column-major: identity rotation at (0, 1, 5), so looking down glTF's -Z with
# +Y up - the glTF default camera orientation.
IDENTITY_AT_0_1_5 = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1, 5, 1]

def test_load_converts_y_up_to_z_up(tmp_path):
	path = write_gltf(tmp_path / "camera.gltf", {"camera": 0, "matrix": IDENTITY_AT_0_1_5}, PERSPECTIVE)

	camera = osgx.gltf.loadCamera(path)

	assert camera is not None

	# glTF (x, y, z) is OSG (x, -z, y): eye (0, 1, 5) -> (0, -5, 1), forward -Z -> +Y, up +Y -> +Z.
	assert_vec_close(camera.viewpoint.eye, osg.Vec3d(0, -5, 1))
	assert_vec_close(camera.viewpoint.center, osg.Vec3d(0, -4, 1))
	assert_vec_close(camera.viewpoint.up, osg.Vec3d(0, 0, 1))
	assert camera.fovy == pytest.approx(40.0, abs=1e-12)
	assert camera.aspectRatio == 1.5
	assert camera.zNear == 0.1
	assert camera.zFar == 100.0

def test_load_translation_and_rotation(tmp_path):
	# 90 degrees about glTF's +Y turns the default -Z view to -X, which is -X in OSG too.
	h = math.sqrt(0.5)
	node = {"camera": 0, "translation": [0, 1, 5], "rotation": [0, h, 0, h]}
	camera = osgx.gltf.loadCamera(write_gltf(tmp_path / "trs.gltf", node, PERSPECTIVE))

	assert camera is not None
	assert_vec_close(camera.viewpoint.eye, osg.Vec3d(0, -5, 1))
	assert_vec_close(camera.viewpoint.center, osg.Vec3d(-1, -5, 1))
	assert_vec_close(camera.viewpoint.up, osg.Vec3d(0, 0, 1))

	# The same pose as a matrix (camera-to-world, column-major).
	node = {"camera": 0, "matrix": [0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 5, 1]}
	other = osgx.gltf.loadCamera(write_gltf(tmp_path / "matrix.gltf", node, PERSPECTIVE))

	assert other is not None
	assert_matrix_close(camera.getViewMatrix(), other.getViewMatrix())

def test_load_without_aspect_ratio(tmp_path):
	perspective = {"type": "perspective", "perspective": {"yfov": 0.7, "znear": 0.1, "zfar": 10.0}}
	node = {"camera": 0, "matrix": IDENTITY_AT_0_1_5}
	camera = osgx.gltf.loadCamera(write_gltf(tmp_path / "camera.gltf", node, perspective))

	assert camera is not None
	assert camera.aspectRatio == 1.0

def test_save_then_load_round_trip(tmp_path):
	viewpoint = osgx.Viewpoint(osg.Vec3d(3.25, -8.5, 2.125), osg.Vec3d(0.5, 0.25, 1.0), osg.Vec3d(0, 0, 1))
	camera = osgx.gltf.Camera(viewpoint, 37.5, 16.0 / 9.0, 0.05, 500.0)
	path = str(tmp_path / "saved.gltf")

	assert osgx.gltf.saveCamera(path, camera)

	loaded = osgx.gltf.loadCamera(path)

	assert loaded is not None

	# Same view and projection. The pose itself comes back with center one unit ahead and up
	# orthogonalized - a glTF camera stores no focus distance.
	assert_matrix_close(loaded.getViewMatrix(), camera.getViewMatrix())
	assert_matrix_close(loaded.getProjectionMatrix(), camera.getProjectionMatrix())
	assert_vec_close(loaded.viewpoint.eye, viewpoint.eye)
	assert abs((loaded.viewpoint.center - loaded.viewpoint.eye).length() - 1.0) < 1e-12

	# And withPivot() recovers the original center, which lies on the view ray.
	assert_vec_close(loaded.viewpoint.withPivot(viewpoint.center).center, viewpoint.center)

def test_saved_file_is_plain_gltf(tmp_path):
	camera = osgx.gltf.Camera(osgx.Viewpoint(osg.Vec3d(0, -5, 1), osg.Vec3d(0, 0, 1)), 40.0, 1.5, 0.1, 100.0)
	path = tmp_path / "saved.gltf"

	assert osgx.gltf.saveCamera(str(path), camera)

	document = json.loads(path.read_text())

	assert document["asset"]["version"] == "2.0"
	assert document["nodes"][0]["camera"] == 0
	assert document["nodes"][0]["matrix"] == pytest.approx(IDENTITY_AT_0_1_5, abs=1e-15)
	assert document["cameras"][0]["type"] == "perspective"
	assert document["cameras"][0]["perspective"]["yfov"] == pytest.approx(math.radians(40.0), abs=1e-15)

@pytest.mark.parametrize("node, camera", (
	# No camera node at all.
	({"matrix": IDENTITY_AT_0_1_5}, PERSPECTIVE),
	# Orthographic.
	(
		{"camera": 0, "matrix": IDENTITY_AT_0_1_5},
		{"type": "orthographic", "orthographic": {"xmag": 1, "ymag": 1, "znear": 0.1, "zfar": 10}},
	),
	# Infinite projection (no zfar).
	(
		{"camera": 0, "matrix": IDENTITY_AT_0_1_5},
		{"type": "perspective", "perspective": {"yfov": 0.7, "aspectRatio": 1.5, "znear": 0.1}},
	),
))
def test_load_rejects_unsupported(tmp_path, node, camera):
	assert osgx.gltf.loadCamera(write_gltf(tmp_path / "bad.gltf", node, camera)) is None

def test_load_missing_file(tmp_path):
	assert osgx.gltf.loadCamera(str(tmp_path / "missing.gltf")) is None

def test_save_rejects_degenerate_viewpoint(tmp_path):
	# up parallel to the view direction: no orientation.
	camera = osgx.gltf.Camera(osgx.Viewpoint(osg.Vec3d(0, 0, 0), osg.Vec3d(0, 0, 5), osg.Vec3d(0, 0, 1)))

	assert not osgx.gltf.saveCamera(str(tmp_path / "bad.gltf"), camera)
