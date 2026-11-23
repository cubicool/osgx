#include "ShaderLibs.hpp"

#include "osgx/Array.hpp"
#include "osgx/Light.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/BufferIndexBinding>
#include <osg/BufferObject>
#include <osg/State>

OSGX_ENABLE_WARNINGS

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace osgx {

void OrbitLightRig::operator()(osg::Node* node, osg::NodeVisitor* nv) {
	float t = nv->getFrameStamp() ? float(nv->getFrameStamp()->getSimulationTime()) : 0.0f;

	if(orbits.size() > static_cast<std::size_t>(MAX_LIGHTS)) {
		throw std::out_of_range("OrbitLightRig has more orbits than LightSet supports");
	}
	if(!lights) throw std::logic_error("OrbitLightRig has no LightSet");

	for(std::size_t i = 0; i < orbits.size(); i++) {
		const auto& o = orbits[i];
		float a = t * o.speed + o.phase;

		lights->setPosition(
			i,
			osg::Vec3(
				center.x() + std::cos(a) * o.radius,
				center.y() + std::sin(a) * o.radius,
				center.z() + o.height
			),
			o.intensity * intensity
		);
	}

	traverse(node, nv);
}

void FlickerLightRig::operator()(osg::Node* node, osg::NodeVisitor* nv) {
	if(!lights) throw std::logic_error("FlickerLightRig has no LightSet");

	const float t = nv->getFrameStamp() ? float(nv->getFrameStamp()->getSimulationTime()) : 0.0f;
	const float phase = t * speed;

	// Three sines at incommensurate frequencies/phases - never repeats on a human timescale, reads
	// as organic flicker rather than a metronome. Weights sum to 1 so `amplitude` stays a true
	// +/- fraction of baseIntensity regardless of how many terms this grows later.
	const float wave =
		0.5f * std::sin(phase * 5.6f) +
		0.3f * std::sin(phase * 11.3f + 1.7f) +
		0.2f * std::sin(phase * 19.1f + 4.2f);

	const osg::Vec4 posIntensity = lights->getPosIntensity(index);
	const osg::Vec3 position(posIntensity.x(), posIntensity.y(), posIntensity.z());

	lights->setPosition(index, position, std::max(0.0f, baseIntensity * (1.0f + amplitude * wave)));

	traverse(node, nv);
}

namespace detail {

// Float offsets into one packed osgx_Light struct (LIGHT_STRUCT_FLOATS=20 floats/80 bytes) -
// must match LIGHT_UNIFORMS' GLSL layout comment in Light.hpp exactly.
constexpr std::size_t POS_INTENSITY_OFFSET = 0; // vec4
constexpr std::size_t COLOR_OFFSET = 4; // vec3
constexpr std::size_t TYPE_OFFSET = 7; // int
constexpr std::size_t DIR_OFFSET = 8; // vec3
constexpr std::size_t SOURCE_RADIUS_OFFSET = 11; // float
constexpr std::size_t SPOT_ANGLES_OFFSET = 12; // vec2
constexpr std::size_t ENABLED_OFFSET = 14; // int
constexpr std::size_t RANGE_OFFSET = 16; // vec2 (near, far)
constexpr std::size_t FALLOFF_OFFSET = 18; // int

// The `type` field is declared `int` on the GLSL side (LIGHT_UNIFORMS) but stored in this
// float-typed backing array - std::bit_cast reinterprets the bit pattern without UB (unlike a
// union-based type pun), which is all that's needed since the GPU reads the same raw bytes back
// as int regardless of how the CPU side labeled the storage.
float intBitsToFloat(int value) { return std::bit_cast<float>(value); }
int floatBitsToInt(float value) { return std::bit_cast<int>(value); }

}

LightSet::LightSet() {
	_lights = new osgx::FloatArray(static_cast<std::size_t>(MAX_LIGHTS * LIGHT_STRUCT_FLOATS));

	std::fill(_lights->begin(), _lights->end(), 0.0f);
	_lights->setBufferObject(new osg::UniformBufferObject());

	// Index 0 until apply() resolves the "osgx::light" slot.
	_binding = new osg::UniformBufferBinding(
		0, _lights, 0, static_cast<GLsizeiptr>(_lights->getTotalDataSize())
	);
	setDataVariance(osg::Object::DYNAMIC);
}

LightSet::LightSet(const LightSet& lights, const osg::CopyOp& copyop):
osg::StateAttribute(lights, copyop),
_lights(static_cast<osgx::FloatArray*>(copyop(lights._lights.get()))) {
	// Index 0 until apply() resolves the "osgx::light" slot.
	_binding = new osg::UniformBufferBinding(
		0, _lights, 0, static_cast<GLsizeiptr>(_lights->getTotalDataSize())
	);
	setDataVariance(osg::Object::DYNAMIC);
}

LightSet::~LightSet() {}

int LightSet::compare(const osg::StateAttribute& sa) const {
	COMPARE_StateAttribute_Types(LightSet, sa)

	COMPARE_StateAttribute_Parameter(_lights)

	return 0;
}

void LightSet::apply(osg::State& state) const {
	resolveBinding(_bindingResolved, _binding.get(), "osgx::light");

	state.applyAttribute(_binding.get());
}

bool LightSet::valid() const {
	return _lights.valid() && _binding.valid();
}

std::size_t LightSet::lightOffset(std::size_t index) const {
	if(!valid()) throw std::logic_error("LightSet is invalid");
	if(index >= static_cast<std::size_t>(MAX_LIGHTS)) throw std::out_of_range("LightSet index out of range");

	return index * LIGHT_STRUCT_FLOATS;
}

float* LightSet::lightFloats(std::size_t index, std::size_t offset) const {
	return &(*_lights)[lightOffset(index) + offset];
}

void LightSet::setPoint(
	std::size_t index,
	const osg::Vec3& position,
	const osg::Vec3& color,
	float intensity,
	float sourceRadius
) const {
	const auto base = lightOffset(index);
	const float typeBits = detail::intBitsToFloat(static_cast<int>(LightType::Point));

	_lights->set(
		{position.x(), position.y(), position.z(), intensity},
		base + detail::POS_INTENSITY_OFFSET
	);
	_lights->set({color.x(), color.y(), color.z()}, base + detail::COLOR_OFFSET);
	_lights->set({typeBits}, base + detail::TYPE_OFFSET);
	_lights->set({sourceRadius}, base + detail::SOURCE_RADIUS_OFFSET);
	_lights->set({detail::intBitsToFloat(1)}, base + detail::ENABLED_OFFSET);
	resetFalloff(base);

	_lights->dirty();
}

void LightSet::setDirectional(
	std::size_t index,
	const osg::Vec3& direction,
	const osg::Vec3& color,
	float intensity
) const {
	const auto base = lightOffset(index);
	const float typeBits = detail::intBitsToFloat(static_cast<int>(LightType::Directional));

	_lights->set({0.0f, 0.0f, 0.0f, intensity}, base + detail::POS_INTENSITY_OFFSET);
	_lights->set({color.x(), color.y(), color.z()}, base + detail::COLOR_OFFSET);
	_lights->set({typeBits}, base + detail::TYPE_OFFSET);
	_lights->set({direction.x(), direction.y(), direction.z()}, base + detail::DIR_OFFSET);
	_lights->set({0.0f}, base + detail::SOURCE_RADIUS_OFFSET);
	_lights->set({detail::intBitsToFloat(1)}, base + detail::ENABLED_OFFSET);
	resetFalloff(base);

	_lights->dirty();
}

void LightSet::setSpot(
	std::size_t index,
	const osg::Vec3& position,
	const osg::Vec3& direction,
	const osg::Vec3& color,
	float intensity,
	float innerConeAngle,
	float outerConeAngle,
	float sourceRadius
) const {
	const auto base = lightOffset(index);
	const float typeBits = detail::intBitsToFloat(static_cast<int>(LightType::Spot));

	_lights->set(
		{position.x(), position.y(), position.z(), intensity},
		base + detail::POS_INTENSITY_OFFSET
	);
	_lights->set({color.x(), color.y(), color.z()}, base + detail::COLOR_OFFSET);
	_lights->set({typeBits}, base + detail::TYPE_OFFSET);
	_lights->set({direction.x(), direction.y(), direction.z()}, base + detail::DIR_OFFSET);
	_lights->set({sourceRadius}, base + detail::SOURCE_RADIUS_OFFSET);
	_lights->set(
		{std::cos(innerConeAngle), std::cos(outerConeAngle)},
		base + detail::SPOT_ANGLES_OFFSET
	);
	_lights->set({detail::intBitsToFloat(1)}, base + detail::ENABLED_OFFSET);
	resetFalloff(base);

	_lights->dirty();
}

void LightSet::setFalloff(
	std::size_t index,
	LightFalloff falloff,
	float range,
	float rangeNear
) const {
	const bool validRange = range > 0.0f && rangeNear >= 0.0f && rangeNear <= range;

	if(falloff != LightFalloff::InverseSquare && !validRange) {
		throw std::invalid_argument("LightSet::setFalloff: needs range > 0 and 0 <= rangeNear <= range");
	}

	const auto base = lightOffset(index);

	_lights->set({rangeNear, range}, base + detail::RANGE_OFFSET);
	_lights->set({detail::intBitsToFloat(static_cast<int>(falloff))}, base + detail::FALLOFF_OFFSET);

	_lights->dirty();
}

void LightSet::resetFalloff(std::size_t base) const {
	_lights->set({0.0f, 0.0f}, base + detail::RANGE_OFFSET);
	_lights->set(
		{detail::intBitsToFloat(static_cast<int>(LightFalloff::InverseSquare))},
		base + detail::FALLOFF_OFFSET
	);
}

void LightSet::setEnabled(std::size_t index, bool enabled) const {
	_lights->set(
		{detail::intBitsToFloat(enabled ? 1 : 0)},
		lightOffset(index) + detail::ENABLED_OFFSET
	);

	_lights->dirty();
}

void LightSet::setPosition(std::size_t index, const osg::Vec3& position, float intensity) const {
	_lights->set(
		{position.x(), position.y(), position.z(), intensity},
		lightOffset(index) + detail::POS_INTENSITY_OFFSET
	);

	_lights->dirty();
}

osg::Vec4 LightSet::getPosIntensity(std::size_t index) const {
	auto* f = lightFloats(index, detail::POS_INTENSITY_OFFSET);

	return osg::Vec4(f[0], f[1], f[2], f[3]);
}

osg::Vec3 LightSet::getColor(std::size_t index) const {
	auto* f = lightFloats(index, detail::COLOR_OFFSET);

	return osg::Vec3(f[0], f[1], f[2]);
}

LightType LightSet::getType(std::size_t index) const {
	auto* f = lightFloats(index, detail::TYPE_OFFSET);

	return static_cast<LightType>(detail::floatBitsToInt(f[0]));
}

bool LightSet::getEnabled(std::size_t index) const {
	auto* f = lightFloats(index, detail::ENABLED_OFFSET);

	return detail::floatBitsToInt(f[0]) != 0;
}

osg::Vec3 LightSet::getDirection(std::size_t index) const {
	auto* f = lightFloats(index, detail::DIR_OFFSET);

	return osg::Vec3(f[0], f[1], f[2]);
}

osg::Vec2 LightSet::getSpotAngles(std::size_t index) const {
	auto* f = lightFloats(index, detail::SPOT_ANGLES_OFFSET);

	return osg::Vec2(f[0], f[1]);
}

float LightSet::getSourceRadius(std::size_t index) const {
	auto* f = lightFloats(index, detail::SOURCE_RADIUS_OFFSET);

	return f[0];
}

LightFalloff LightSet::getFalloff(std::size_t index) const {
	auto* f = lightFloats(index, detail::FALLOFF_OFFSET);

	return static_cast<LightFalloff>(detail::floatBitsToInt(f[0]));
}

osg::Vec2 LightSet::getRange(std::size_t index) const {
	auto* f = lightFloats(index, detail::RANGE_OFFSET);

	return osg::Vec2(f[0], f[1]);
}

void registerLightShaderLibs() {
	static constexpr ShaderLib libs[] = {
		{"POINT_LIGHT_RADIANCE", "osgx_PointLightRadiance", POINT_LIGHT_RADIANCE},
		{"LIGHT_UNIFORMS", "osgx_LightUniforms", LIGHT_UNIFORMS},
		{"DIRECTIONAL_LIGHT_RADIANCE", "osgx_DirectionalLightRadiance", DIRECTIONAL_LIGHT_RADIANCE},
		{"SPOT_LIGHT_RADIANCE", "osgx_SpotLightRadiance", SPOT_LIGHT_RADIANCE},
		{"LIGHT_SAMPLE", "osgx_SampleLight", LIGHT_SAMPLE},
		{"SPHERE_LIGHT_SPECULAR", "osgx_SphereLightDir", SPHERE_LIGHT_SPECULAR},
		{"DIRECT_LIGHTING_DECL", "osgx_DirectLighting", DIRECT_LIGHTING_DECL}
	};
	::osgx::registerShaderLibs("osgx::light", libs);
}

}
