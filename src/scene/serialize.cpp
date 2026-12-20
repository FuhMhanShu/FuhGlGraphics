#include "fuhglgraphics/scene/serialize.hpp"

#include "fuhglgraphics/render/effects.hpp"
#include "fuhglgraphics/scene/component.hpp"
#include "fuhglgraphics/scene/node.hpp"
#include "fuhglgraphics/scene/solid_shapes.hpp"

#include <fuhgl/render/mesh.hpp>

#include <cstdio>
#include <fstream>
#include <sstream>

namespace fuhglgraphics::scene {

namespace {

io::Json vec3Json(const fuhgl::math::Vec3& v) {
    io::Json j;
    j.type = io::Json::Type::Array;
    for (float f : {v.x, v.y, v.z}) {
        io::Json n;
        n.type = io::Json::Type::Number;
        n.number = f;
        j.arr.push_back(n);
    }
    return j;
}

io::Json numJson(double v) {
    io::Json n;
    n.type = io::Json::Type::Number;
    n.number = v;
    return n;
}

io::Json strJson(const std::string& s) {
    io::Json j;
    j.type = io::Json::Type::String;
    j.str = s;
    return j;
}

io::Json boolJson(bool b) {
    io::Json j;
    j.type = io::Json::Type::Bool;
    j.boolean = b;
    return j;
}

io::Json mat4Json(const fuhgl::math::Mat4& m) {
    io::Json j;
    j.type = io::Json::Type::Array;
    for (int i = 0; i < 16; ++i) j.arr.push_back(numJson(m.data()[i]));
    return j;
}

fuhgl::math::Vec3 vec3Of(const io::Json& j, const fuhgl::math::Vec3& def) {
    if (j.type != io::Json::Type::Array || j.arr.size() < 3) return def;
    return {static_cast<float>(j.arr[0].asNumber(def.x)), static_cast<float>(j.arr[1].asNumber(def.y)),
            static_cast<float>(j.arr[2].asNumber(def.z))};
}

io::Json effectsToJsonImpl(const Effects& fx) {
    io::Json j;
    j.type = io::Json::Type::Object;
    io::Json list;
    list.type = io::Json::Type::Array;
    for (render::Effect e : fx.list) list.arr.push_back(strJson(render::effectName(e)));
    j.obj["list"] = list;
    io::Json p;
    p.type = io::Json::Type::Object;
    const EffectParams& q = fx.params;
    p.obj["exposure"] = numJson(q.exposure);
    p.obj["taaBlend"] = numJson(q.taaBlend);
    p.obj["upscaleSharpness"] = numJson(q.upscaleSharpness);
    p.obj["shadowStrength"] = numJson(q.shadowStrength);
    p.obj["shadowCenter"] = vec3Json(q.shadowCenter);
    p.obj["shadowRadius"] = numJson(q.shadowRadius);
    p.obj["shadowZNear"] = numJson(q.shadowZNear);
    p.obj["shadowZFar"] = numJson(q.shadowZFar);
    p.obj["shadowFilter"] = numJson(static_cast<int>(q.shadowFilter));
    p.obj["shadowSnapToTexels"] = boolJson(q.shadowSnapToTexels);
    p.obj["shadowCascadeBlend"] = numJson(q.shadowCascadeBlend);
    p.obj["shadowLightSize"] = numJson(q.shadowLightSize);
    p.obj["shadowMinVariance"] = numJson(q.shadowMinVariance);
    p.obj["shadowNormalOffset"] = numJson(q.shadowNormalOffset);
    p.obj["shadowPcfRadius"] = numJson(q.shadowPcfRadius);
    p.obj["renderScale"] = numJson(q.renderScale);
    p.obj["msaaSamples"] = numJson(q.msaaSamples);
    p.obj["shadowMapSize"] = numJson(q.shadowMapSize);
    p.obj["csmCascades"] = numJson(q.csmCascades);
    p.obj["lightProbeStrength"] = numJson(q.lightProbeStrength);
    p.obj["dofFocusDist"] = numJson(q.dofFocusDist);
    p.obj["dofStrength"] = numJson(q.dofStrength);
    p.obj["dofMaxCoC"] = numJson(q.dofMaxCoC);
    p.obj["ssaoRadius"] = numJson(q.ssaoRadius);
    p.obj["ssaoIntensity"] = numJson(q.ssaoIntensity);
    p.obj["ssaoBias"] = numJson(q.ssaoBias);
    p.obj["ssaoSamples"] = numJson(q.ssaoSamples);
    p.obj["ssrMaxSteps"] = numJson(q.ssrMaxSteps);
    p.obj["ssrThickness"] = numJson(q.ssrThickness);
    p.obj["ssrMaxDist"] = numJson(q.ssrMaxDist);
    p.obj["ssrStrength"] = numJson(q.ssrStrength);
    p.obj["bloomThreshold"] = numJson(q.bloomThreshold);
    p.obj["bloomStrength"] = numJson(q.bloomStrength);
    p.obj["bloomRadius"] = numJson(q.bloomRadius);
    p.obj["volumetricDensity"] = numJson(q.volumetricDensity);
    p.obj["volumetricCloudiness"] = numJson(q.volumetricCloudiness);
    p.obj["volumetricHeightFalloff"] = numJson(q.volumetricHeightFalloff);
    p.obj["volumetricNoiseScale"] = numJson(q.volumetricNoiseScale);
    p.obj["volumetricAnisotropy"] = numJson(q.volumetricAnisotropy);
    p.obj["volumetricMaxDist"] = numJson(q.volumetricMaxDist);
    p.obj["volumetricStrength"] = numJson(q.volumetricStrength);
    p.obj["volumetricSteps"] = numJson(q.volumetricSteps);
    p.obj["volumetricPointLights"] = numJson(q.volumetricPointLights);
    p.obj["wetnessAmount"] = numJson(q.wetnessAmount);
    p.obj["wetnessPuddle"] = numJson(q.wetnessPuddle);
    p.obj["wetnessNoiseScale"] = numJson(q.wetnessNoiseScale);
    p.obj["tonemapOperator"] = numJson(q.tonemapOperator);
    p.obj["autoExposureKey"] = numJson(q.autoExposureKey);
    p.obj["autoExposureMinEv"] = numJson(q.autoExposureMinEv);
    p.obj["autoExposureMaxEv"] = numJson(q.autoExposureMaxEv);
    p.obj["autoExposureSpeedUp"] = numJson(q.autoExposureSpeedUp);
    p.obj["autoExposureSpeedDown"] = numJson(q.autoExposureSpeedDown);
    p.obj["vignette"] = numJson(q.vignette);
    p.obj["filmGrain"] = numJson(q.filmGrain);
    p.obj["terrainLayerMaterialId"] = numJson(q.terrainLayerMaterialId);
    p.obj["wearMaterialMask"] = numJson(q.wearMaterialMask);
    p.obj["terrainLayerScale"] = numJson(q.terrainLayerScale);
    p.obj["terrainLayerRockSlope"] = numJson(q.terrainLayerRockSlope);
    p.obj["terrainLayerMudLevel"] = numJson(q.terrainLayerMudLevel);
    p.obj["terrainLayerDirt"] = numJson(q.terrainLayerDirt);
    p.obj["terrainLayerDetail"] = numJson(q.terrainLayerDetail);
    p.obj["wearEdge"] = numJson(q.wearEdge);
    p.obj["wearGrime"] = numJson(q.wearGrime);
    p.obj["wearMoss"] = numJson(q.wearMoss);
    p.obj["wearDust"] = numJson(q.wearDust);
    p.obj["wearRadius"] = numJson(q.wearRadius);
    p.obj["atmosphereHaze"] = numJson(q.atmosphereHaze);
    p.obj["atmosphereRayleigh"] = numJson(q.atmosphereRayleigh);
    p.obj["atmosphereSunIntensity"] = numJson(q.atmosphereSunIntensity);
    p.obj["atmosphereSkyExposure"] = numJson(q.atmosphereSkyExposure);
    p.obj["atmosphereAerialScale"] = numJson(q.atmosphereAerialScale);
    p.obj["atmosphereAerialStrength"] = numJson(q.atmosphereAerialStrength);
    p.obj["atmosphereGroundAltitude"] = numJson(q.atmosphereGroundAltitude);
    p.obj["cloudShadowStrength"] = numJson(q.cloudShadowStrength);
    p.obj["vegetationWindStrength"] = numJson(q.vegetationWindStrength);
    p.obj["vegetationWindSpeed"] = numJson(q.vegetationWindSpeed);
    p.obj["vegetationWindDirection"] = numJson(q.vegetationWindDirection);
    p.obj["vegetationWindGust"] = numJson(q.vegetationWindGust);
    p.obj["vegetationWindFlutter"] = numJson(q.vegetationWindFlutter);
    p.obj["vegetationWindMaterialMask"] = numJson(q.vegetationWindMaterialMask);
    p.obj["impostorDistanceScale"] = numJson(q.impostorDistanceScale);
    p.obj["comicLevels"] = numJson(q.comicLevels);
    p.obj["comicEdgeStrength"] = numJson(q.comicEdgeStrength);
    p.obj["comicEdgeThreshold"] = numJson(q.comicEdgeThreshold);
    p.obj["comicSaturation"] = numJson(q.comicSaturation);
    p.obj["comicInkColor"] = vec3Json(q.comicInkColor);
    j.obj["params"] = p;
    return j;
}

bool setParamField(EffectParams& q, const std::string& name, const io::Json& v) {
#define P_NUM(field)     if (name == #field) { q.field = static_cast<float>(v.asNumber(q.field)); return true; }
#define P_INT(field)     if (name == #field) { q.field = v.asInt(q.field); return true; }
#define P_BOOL(field)     if (name == #field) { q.field = v.asBool(q.field); return true; }
#define P_VEC3(field)     if (name == #field) { q.field = vec3Of(v, q.field); return true; }
    P_NUM(exposure) P_NUM(taaBlend) P_NUM(upscaleSharpness) P_NUM(shadowStrength)
    P_VEC3(shadowCenter) P_NUM(shadowRadius) P_NUM(shadowZNear) P_NUM(shadowZFar)
    P_BOOL(shadowSnapToTexels) P_NUM(shadowCascadeBlend) P_NUM(shadowLightSize)
    if (name == "shadowFilter") {
        q.shadowFilter = static_cast<fuhgl::render::ShadowFilter>(v.asInt(static_cast<int>(q.shadowFilter)));
        return true;
    }
    P_NUM(shadowMinVariance) P_NUM(shadowNormalOffset) P_NUM(shadowPcfRadius)
    P_NUM(renderScale) P_INT(msaaSamples) P_INT(shadowMapSize) P_INT(csmCascades)
    P_NUM(lightProbeStrength) P_NUM(dofFocusDist) P_NUM(dofStrength) P_NUM(dofMaxCoC)
    P_NUM(ssaoRadius) P_NUM(ssaoIntensity) P_NUM(ssaoBias) P_INT(ssaoSamples)
    P_INT(ssrMaxSteps) P_NUM(ssrThickness) P_NUM(ssrMaxDist) P_NUM(ssrStrength)
    P_NUM(bloomThreshold) P_NUM(bloomStrength) P_NUM(bloomRadius)
    P_NUM(volumetricDensity) P_NUM(volumetricCloudiness) P_NUM(volumetricHeightFalloff)
    P_NUM(volumetricNoiseScale) P_NUM(volumetricAnisotropy) P_NUM(volumetricMaxDist)
    P_NUM(volumetricStrength) P_INT(volumetricSteps) P_NUM(volumetricPointLights)
    P_NUM(wetnessAmount) P_NUM(wetnessPuddle) P_NUM(wetnessNoiseScale)
    P_NUM(comicLevels) P_NUM(comicEdgeStrength) P_NUM(comicEdgeThreshold) P_NUM(comicSaturation)
    P_VEC3(comicInkColor)
    P_NUM(autoExposureKey) P_NUM(autoExposureMinEv) P_NUM(autoExposureMaxEv)
    P_NUM(autoExposureSpeedUp) P_NUM(autoExposureSpeedDown) P_NUM(vignette) P_NUM(filmGrain)
    P_INT(terrainLayerMaterialId) P_INT(wearMaterialMask)
    P_NUM(terrainLayerScale) P_NUM(terrainLayerRockSlope) P_NUM(terrainLayerMudLevel) P_NUM(terrainLayerDirt) P_NUM(terrainLayerDetail) P_NUM(wearEdge) P_NUM(wearGrime) P_NUM(wearMoss) P_NUM(wearDust) P_NUM(wearRadius)
    P_NUM(atmosphereHaze) P_NUM(atmosphereRayleigh) P_NUM(atmosphereSunIntensity) P_NUM(atmosphereSkyExposure) P_NUM(atmosphereAerialScale) P_NUM(atmosphereAerialStrength) P_NUM(atmosphereGroundAltitude) P_NUM(cloudShadowStrength)
    P_NUM(vegetationWindStrength) P_NUM(vegetationWindSpeed) P_NUM(vegetationWindDirection) P_NUM(vegetationWindGust)
    P_NUM(vegetationWindFlutter) P_INT(vegetationWindMaterialMask) P_NUM(impostorDistanceScale)
    if (name == "tonemapOperator") {
        if (v.isString()) {
            const std::string op = v.asString();
            if (op == "aces") q.tonemapOperator = 0;
            else if (op == "reinhard") q.tonemapOperator = 1;
            else if (op == "uncharted2") q.tonemapOperator = 2;
            else if (op == "linear") q.tonemapOperator = 3;
            else if (op == "agx") q.tonemapOperator = 4;
            else return false;
        } else {
            q.tonemapOperator = v.asInt(q.tonemapOperator);
        }
        return true;
    }
#undef P_NUM
#undef P_INT
#undef P_BOOL
#undef P_VEC3
    return false;
}

bool effectsFromJsonImpl(const io::Json& j, Effects& fx, std::string* err) {
    fx = Effects{};
    const io::Json* list = j.find("list");
    if (list && list->type == io::Json::Type::Array) {
        for (const io::Json& e : list->arr) {
            render::Effect eff;
            if (!render::effectFromName(e.asString(), eff)) {
                if (err) *err = "unknown effect name: " + e.asString();
                return false;
            }
            fx.enable(eff);
        }
    }
    const io::Json* p = j.find("params");
    if (p && p->type == io::Json::Type::Object) {
        for (const auto& kv : p->obj) setParamField(fx.params, kv.first, kv.second);
    }
    return true;
}

io::Json lightToJson(const fuhgl::render::Light& l) {
    io::Json j;
    j.type = io::Json::Type::Object;
    j.obj["position"] = vec3Json(l.position);
    j.obj["color"] = vec3Json(l.color);
    j.obj["intensity"] = numJson(l.intensity);
    j.obj["type"] = numJson(static_cast<int>(l.type));
    j.obj["direction"] = vec3Json(l.direction);
    j.obj["attenuationConstant"] = numJson(l.attenuationConstant);
    j.obj["attenuationLinear"] = numJson(l.attenuationLinear);
    j.obj["attenuationQuadratic"] = numJson(l.attenuationQuadratic);
    j.obj["range"] = numJson(l.range);
    j.obj["coneInner"] = numJson(l.coneInner);
    j.obj["coneOuter"] = numJson(l.coneOuter);
    return j;
}

fuhgl::render::Light lightFromJson(const io::Json& j) {
    fuhgl::render::Light l;
    l.position = vec3Of(j.at("position"), l.position);
    l.color = vec3Of(j.at("color"), l.color);
    l.intensity = static_cast<float>(j.at("intensity").asNumber(l.intensity));
    l.type = static_cast<fuhgl::render::LightType>(j.at("type").asInt(static_cast<int>(l.type)));
    l.direction = vec3Of(j.at("direction"), l.direction);
    l.attenuationConstant = static_cast<float>(j.at("attenuationConstant").asNumber(l.attenuationConstant));
    l.attenuationLinear = static_cast<float>(j.at("attenuationLinear").asNumber(l.attenuationLinear));
    l.attenuationQuadratic = static_cast<float>(j.at("attenuationQuadratic").asNumber(l.attenuationQuadratic));
    l.range = static_cast<float>(j.at("range").asNumber(l.range));
    l.coneInner = static_cast<float>(j.at("coneInner").asNumber(l.coneInner));
    l.coneOuter = static_cast<float>(j.at("coneOuter").asNumber(l.coneOuter));
    return l;
}

io::Json decalToJson(const render::Decal& d) {
    io::Json j;
    j.type = io::Json::Type::Object;
    j.obj["halfExtents"] = vec3Json(d.halfExtents);
    j.obj["albedo"] = vec3Json(d.albedo);
    j.obj["opacity"] = numJson(d.opacity);
    j.obj["materialIdMask"] = numJson(d.materialIdMask);
    return j;
}

io::Json clipToJson(const anim::AnimationClip& c) {
    io::Json j;
    j.type = io::Json::Type::Object;
    j.obj["name"] = strJson(c.name);
    j.obj["duration"] = numJson(c.duration);
    io::Json chs;
    chs.type = io::Json::Type::Array;
    for (const anim::TrsChannel& ch : c.channels) {
        io::Json cj;
        cj.type = io::Json::Type::Object;
        cj.obj["nodeName"] = strJson(ch.nodeName);
        auto arrOf = [](const std::vector<float>& v) {
            io::Json a;
            a.type = io::Json::Type::Array;
            for (float f : v) a.arr.push_back(numJson(f));
            return a;
        };
        cj.obj["times"] = arrOf(ch.times);
        io::Json ts, rs, ss;
        ts.type = rs.type = ss.type = io::Json::Type::Array;
        for (const auto& t : ch.translations) ts.arr.push_back(vec3Json(t));
        for (const auto& r : ch.rotations) {
            io::Json q;
            q.type = io::Json::Type::Array;
            for (float f : {r.x, r.y, r.z, r.w}) q.arr.push_back(numJson(f));
            rs.arr.push_back(q);
        }
        for (const auto& s : ch.scales) ss.arr.push_back(vec3Json(s));
        cj.obj["translations"] = ts;
        cj.obj["rotations"] = rs;
        cj.obj["scales"] = ss;
        chs.arr.push_back(cj);
    }
    j.obj["channels"] = chs;
    return j;
}

io::Json nodeToJson(const Node& n, const MeshSpecFn& specOf) {
    io::Json j;
    j.type = io::Json::Type::Object;
    j.obj["name"] = strJson(n.name());
    j.obj["translation"] = vec3Json(n.translation);
    {
        io::Json q;
        q.type = io::Json::Type::Array;
        for (float f : {n.rotation.x, n.rotation.y, n.rotation.z, n.rotation.w}) q.arr.push_back(numJson(f));
        j.obj["rotation"] = q;
    }
    j.obj["scale"] = vec3Json(n.scale);
    j.obj["effects"] = effectsToJsonImpl(n.effects);
    {
        io::Json in;
        in.type = io::Json::Type::Object;
        in.obj["enabled"] = boolJson(n.instancing.enabled);
        in.obj["culled"] = boolJson(n.instancing.culled);
        in.obj["count"] = numJson(n.instancing.count);
        in.obj["layout"] = strJson(n.instancing.layout == InstanceLayout::Grid     ? "grid"
                                   : n.instancing.layout == InstanceLayout::Random ? "random"
                                                                                   : "explicit");
        in.obj["extent"] = vec3Json(n.instancing.extent);
        in.obj["seed"] = numJson(n.instancing.seed);
        j.obj["instancing"] = in;
    }
    io::Json comps;
    comps.type = io::Json::Type::Array;
    for (const auto& c : n.components()) {
        if (const MeshComponent* mc = dynamic_cast<const MeshComponent*>(c.get())) {
            io::Json m;
            m.type = io::Json::Type::Object;
            m.obj["type"] = strJson("mesh");
            io::Json entries;
            entries.type = io::Json::Type::Array;
            for (const MeshEntry& e : mc->meshes) {
                io::Json ej;
                ej.type = io::Json::Type::Object;
                // mesh spec: procedural shapes only (GL meshes are re-created by the resolver);
                // the glTF loader keeps its own path — here we store the entry's data + a
                // shape hint when the mesh is a known primitive (box/quad) is not recoverable,
                // so mesh-less entries serialize with "mesh": null unless the app provides a spec
                ej.obj["mesh"] = specOf && e.mesh ? specOf(e.mesh) : io::Json{}; // null = not rebuildable
                ej.obj["localOffset"] = mat4Json(e.localOffset);
                ej.obj["castShadow"] = boolJson(e.castShadow);
                ej.obj["materialId"] = numJson(e.materialId);
                ej.obj["albedo"] = vec3Json(e.albedo);
                ej.obj["emissive"] = vec3Json(e.emissive);
                ej.obj["metallic"] = numJson(e.metallic);
                ej.obj["roughness"] = numJson(e.roughness);
                ej.obj["ao"] = numJson(e.ao);
                ej.obj["subsurface"] = numJson(e.subsurface); // G33
                ej.obj["wind"] = numJson(e.wind);             // P4
                ej.obj["impostorDistance"] = numJson(e.impostorDistance);
                ej.obj["parallaxScale"] = numJson(e.parallaxScale); // heightMap texture itself is not serializable (like albedoTexture)
                ej.obj["parallaxLayers"] = numJson(e.parallaxLayers);
                // texture file references (the GL textures are re-created on load by the TextureResolver)
                if (!e.albedoTexturePath.empty()) ej.obj["albedoTexture"] = strJson(e.albedoTexturePath);
                if (!e.normalMapPath.empty()) ej.obj["normalMap"] = strJson(e.normalMapPath);
                entries.arr.push_back(ej);
            }
            m.obj["entries"] = entries;
            comps.arr.push_back(m);
        } else if (const LightComponent* lc = dynamic_cast<const LightComponent*>(c.get())) {
            io::Json m;
            m.type = io::Json::Type::Object;
            m.obj["type"] = strJson("light");
            m.obj["light"] = lightToJson(lc->light);
            comps.arr.push_back(m);
        } else if (const DecalComponent* dc = dynamic_cast<const DecalComponent*>(c.get())) {
            io::Json m;
            m.type = io::Json::Type::Object;
            m.obj["type"] = strJson("decal");
            m.obj["decal"] = decalToJson(dc->decal);
            comps.arr.push_back(m);
        } else if (const AnimationComponent* ac = dynamic_cast<const AnimationComponent*>(c.get())) {
            io::Json m;
            m.type = io::Json::Type::Object;
            m.obj["type"] = strJson("animation");
            io::Json clips;
            clips.type = io::Json::Type::Array;
            for (const anim::AnimationClip& cl : ac->player.clips()) clips.arr.push_back(clipToJson(cl));
            m.obj["clips"] = clips;
            comps.arr.push_back(m);
        } else if (const WeatherComponent* wc = dynamic_cast<const WeatherComponent*>(c.get())) {
            // G38: weather state (pure CPU, no GL) round-trips fully: seed, target type,
            // current params, time of day, day length, latitude, day of year, moon phase
            io::Json m;
            m.type = io::Json::Type::Object;
            m.obj["type"] = strJson("weather");
            m.obj["target"] = strJson(weather::weatherTypeName(wc->system.targetType()));
            m.obj["seed"] = numJson(static_cast<double>(wc->system.seed()));
            m.obj["timeOfDay"] = numJson(wc->system.timeOfDay());
            m.obj["dayLengthSeconds"] = numJson(wc->system.dayLengthSeconds());
            m.obj["latitudeDeg"] = numJson(wc->system.latitudeDeg());
            m.obj["dayOfYear"] = numJson(wc->system.dayOfYear());
            m.obj["moonPhase"] = numJson(wc->system.moonPhase());
            const weather::WeatherParams& wp = wc->system.params();
            io::Json p;
            p.type = io::Json::Type::Object;
            p.obj["cloudCoverage"] = numJson(wp.cloudCoverage);
            p.obj["cloudDensity"] = numJson(wp.cloudDensity);
            p.obj["fogDensity"] = numJson(wp.fogDensity);
            p.obj["rainIntensity"] = numJson(wp.rainIntensity);
            p.obj["stormIntensity"] = numJson(wp.stormIntensity);
            p.obj["windSpeed"] = numJson(wp.windSpeed);
            p.obj["windDirection"] = numJson(wp.windDirection);
            p.obj["sunVisibility"] = numJson(wp.sunVisibility);
            p.obj["wetness"] = numJson(wp.wetness);
            m.obj["params"] = p;
            comps.arr.push_back(m);
        }
        // ParticleEmitterComponent / LightProbeComponent / WaterComponent: GL resources, skipped
    }
    j.obj["components"] = comps;
    io::Json children;
    children.type = io::Json::Type::Array;
    for (const auto& ch : n.children()) children.arr.push_back(nodeToJson(*ch, specOf));
    j.obj["children"] = children;
    return j;
}

bool nodeFromJson(Node& n, const io::Json& j, const MeshResolver& resolveMesh,
                  std::vector<std::unique_ptr<fuhgl::render::Mesh>>& arena, std::string* err,
                  int depth, const TextureResolver& resolveTexture) {
    if (depth > 64) {
        if (err) *err = "node hierarchy too deep";
        return false;
    }
    n.setName(j.at("name").asString(n.name()));
    n.translation = vec3Of(j.at("translation"), n.translation);
    {
        const io::Json& q = j.at("rotation");
        if (q.type == io::Json::Type::Array && q.arr.size() >= 4)
            n.rotation = fuhgl::math::Quat{static_cast<float>(q.arr[0].asNumber(0)),
                                            static_cast<float>(q.arr[1].asNumber(0)),
                                            static_cast<float>(q.arr[2].asNumber(0)),
                                            static_cast<float>(q.arr[3].asNumber(1))};
    }
    n.scale = vec3Of(j.at("scale"), n.scale);
    n.touch(); // B3c: the in-place root rebuild keeps its record
    {
        const io::Json& fx = j.at("effects");
        if (fx.type == io::Json::Type::Object && !effectsFromJsonImpl(fx, n.effects, err)) return false;
    }
    {
        const io::Json& in = j.at("instancing");
        if (in.type == io::Json::Type::Object) {
            n.instancing.enabled = in.at("enabled").asBool(false);
            n.instancing.culled = in.at("culled").asBool(false);
            n.instancing.count = in.at("count").asInt(0);
            const std::string lay = in.at("layout").asString();
            n.instancing.layout = lay == "random"     ? InstanceLayout::Random
                                  : lay == "explicit" ? InstanceLayout::Explicit
                                                      : InstanceLayout::Grid;
            n.instancing.extent = vec3Of(in.at("extent"), n.instancing.extent);
            n.instancing.seed = static_cast<unsigned>(in.at("seed").asNumber(1));
        }
    }
    const io::Json* comps = j.find("components");
    if (comps && comps->type == io::Json::Type::Array) {
        for (const io::Json& c : comps->arr) {
            const std::string type = c.at("type").asString();
            if (type == "mesh") {
                MeshComponent& mc = n.attach<MeshComponent>();
                const io::Json* entries = c.find("entries");
                if (entries && entries->type == io::Json::Type::Array) {
                    for (const io::Json& ej : entries->arr) {
                        MeshEntry e;
                        const io::Json* ms = ej.find("mesh");
                        if (ms && ms->type != io::Json::Type::Null && resolveMesh) {
                            if (auto m = resolveMesh(*ms)) {
                                arena.push_back(std::move(m));
                                e.mesh = arena.back().get();
                            }
                        }
                        const io::Json& lo = ej.at("localOffset");
                        if (lo.type == io::Json::Type::Array && lo.arr.size() >= 16) {
                            for (int i = 0; i < 16; ++i)
                                e.localOffset.data()[i] = static_cast<float>(lo.arr[static_cast<std::size_t>(i)].asNumber(0));
                        }
                        e.castShadow = ej.at("castShadow").asBool(true);
                        e.materialId = static_cast<std::uint32_t>(ej.at("materialId").asNumber(0));
                        e.albedo = vec3Of(ej.at("albedo"), e.albedo);
                        e.emissive = vec3Of(ej.at("emissive"), e.emissive);
                        e.metallic = static_cast<float>(ej.at("metallic").asNumber(e.metallic));
                        e.roughness = static_cast<float>(ej.at("roughness").asNumber(e.roughness));
                        e.ao = static_cast<float>(ej.at("ao").asNumber(e.ao));
                        e.subsurface = static_cast<float>(ej.at("subsurface").asNumber(e.subsurface)); // G33
                        e.wind = static_cast<float>(ej.at("wind").asNumber(e.wind)); // P4
                        e.impostorDistance = static_cast<float>(ej.at("impostorDistance").asNumber(e.impostorDistance));
                        e.parallaxScale = static_cast<float>(ej.at("parallaxScale").asNumber(e.parallaxScale));
                        e.parallaxLayers = ej.at("parallaxLayers").asInt(e.parallaxLayers);
                        e.albedoTexturePath = ej.at("albedoTexture").asString("");
                        e.normalMapPath = ej.at("normalMap").asString("");
                        if (resolveTexture) { // a missing file leaves the pointer null; the path is kept
                            if (!e.albedoTexturePath.empty()) e.albedoTexture = resolveTexture(e.albedoTexturePath);
                            if (!e.normalMapPath.empty()) e.normalMap = resolveTexture(e.normalMapPath);
                        }
                        mc.meshes.push_back(e);
                    }
                }
            } else if (type == "light") {
                n.attach<LightComponent>().light = lightFromJson(c.at("light"));
            } else if (type == "decal") {
                const io::Json& d = c.at("decal");
                DecalComponent& dc = n.attach<DecalComponent>();
                dc.decal.halfExtents = vec3Of(d.at("halfExtents"), dc.decal.halfExtents);
                dc.decal.albedo = vec3Of(d.at("albedo"), dc.decal.albedo);
                dc.decal.opacity = static_cast<float>(d.at("opacity").asNumber(dc.decal.opacity));
                dc.decal.materialIdMask = static_cast<std::uint32_t>(d.at("materialIdMask").asNumber(static_cast<double>(dc.decal.materialIdMask)));
            } else if (type == "animation") {
                AnimationComponent& ac = n.attach<AnimationComponent>();
                const io::Json* clips = c.find("clips");
                if (clips && clips->type == io::Json::Type::Array) {
                    for (const io::Json& cj : clips->arr) {
                        anim::AnimationClip clip;
                        clip.name = cj.at("name").asString();
                        clip.duration = static_cast<float>(cj.at("duration").asNumber(0));
                        const io::Json* chs = cj.find("channels");
                        if (chs && chs->type == io::Json::Type::Array) {
                            for (const io::Json& chj : chs->arr) {
                                anim::TrsChannel ch;
                                ch.nodeName = chj.at("nodeName").asString();
                                auto floatsOf = [](const io::Json& a) {
                                    std::vector<float> v;
                                    if (a.type == io::Json::Type::Array)
                                        for (const io::Json& x : a.arr)
                                            v.push_back(static_cast<float>(x.asNumber(0)));
                                    return v;
                                };
                                ch.times = floatsOf(chj.at("times"));
                                const io::Json& ts = chj.at("translations");
                                if (ts.type == io::Json::Type::Array)
                                    for (const io::Json& t : ts.arr)
                                        ch.translations.push_back(vec3Of(t, {0, 0, 0}));
                                const io::Json& rs = chj.at("rotations");
                                if (rs.type == io::Json::Type::Array)
                                    for (const io::Json& q : rs.arr)
                                        if (q.type == io::Json::Type::Array && q.arr.size() >= 4)
                                            ch.rotations.push_back(fuhgl::math::Quat{
                                                static_cast<float>(q.arr[0].asNumber(0)),
                                                static_cast<float>(q.arr[1].asNumber(0)),
                                                static_cast<float>(q.arr[2].asNumber(0)),
                                                static_cast<float>(q.arr[3].asNumber(1))});
                                const io::Json& ss = chj.at("scales");
                                if (ss.type == io::Json::Type::Array)
                                    for (const io::Json& sv : ss.arr)
                                        ch.scales.push_back(vec3Of(sv, {1, 1, 1}));
                                clip.channels.push_back(std::move(ch));
                            }
                        }
                        ac.player.addClip(clip);
                    }
                }
            } else if (type == "weather") {
                // G38: reconstruct the WeatherSystem with the saved seed, then restore the
                // exact state (target type, params, time of day, day length, latitude)
                WeatherComponent& wc = n.attach<WeatherComponent>();
                wc.system = weather::WeatherSystem(
                    static_cast<std::uint32_t>(c.at("seed").asNumber(wc.system.seed())));
                weather::WeatherType t;
                if (weather::weatherTypeFromName(c.at("target").asString().c_str(), t))
                    wc.system.setTarget(t, 0.f);
                const io::Json& p = c.at("params");
                weather::WeatherParams wp = wc.system.params();
                wp.cloudCoverage = static_cast<float>(p.at("cloudCoverage").asNumber(wp.cloudCoverage));
                wp.cloudDensity = static_cast<float>(p.at("cloudDensity").asNumber(wp.cloudDensity));
                wp.fogDensity = static_cast<float>(p.at("fogDensity").asNumber(wp.fogDensity));
                wp.rainIntensity = static_cast<float>(p.at("rainIntensity").asNumber(wp.rainIntensity));
                wp.stormIntensity = static_cast<float>(p.at("stormIntensity").asNumber(wp.stormIntensity));
                wp.windSpeed = static_cast<float>(p.at("windSpeed").asNumber(wp.windSpeed));
                wp.windDirection = static_cast<float>(p.at("windDirection").asNumber(wp.windDirection));
                wp.sunVisibility = static_cast<float>(p.at("sunVisibility").asNumber(wp.sunVisibility));
                wp.wetness = static_cast<float>(p.at("wetness").asNumber(wp.wetness));
                wc.system.setParams(wp);
                wc.system.setTimeOfDay(static_cast<float>(c.at("timeOfDay").asNumber(12)));
                wc.system.setDayLengthSeconds(static_cast<float>(c.at("dayLengthSeconds").asNumber(600)));
                wc.system.setLatitudeDeg(static_cast<float>(c.at("latitudeDeg").asNumber(45)));
                wc.system.setDayOfYear(static_cast<int>(c.at("dayOfYear").asNumber(80)));
                wc.system.setMoonPhase(static_cast<float>(c.at("moonPhase").asNumber(0.5)));
            }
        }
    }
    const io::Json* children = j.find("children");
    if (children && children->type == io::Json::Type::Array) {
        for (const io::Json& chj : children->arr) {
            Node& child = n.createChild();
            if (!nodeFromJson(child, chj, resolveMesh, arena, err, depth + 1, resolveTexture)) return false;
        }
    }
    return true;
}

} // namespace

io::Json effectsToJson(const Effects& fx) { return effectsToJsonImpl(fx); }

bool effectsFromJson(const io::Json& j, Effects& fx, std::string* err) {
    return effectsFromJsonImpl(j, fx, err);
}

bool setEffectParam(EffectParams& p, const std::string& name, const io::Json& value,
                    std::string* err) {
    if (setParamField(p, name, value)) return true;
    if (err) *err = "unknown effect parameter: " + name;
    return false;
}

io::Json effectParamToJson(const EffectParams& p, const std::string& name) {
    Effects fx;
    fx.params = p;
    io::Json j = effectsToJsonImpl(fx);
    const io::Json* params = j.find("params");
    if (params) {
        const io::Json* v = params->find(name);
        if (v) return *v;
    }
    return io::Json{};
}

std::vector<std::string> effectParamNames() {
    return {"exposure", "taaBlend", "upscaleSharpness", "shadowStrength", "shadowCenter",
            "shadowRadius", "shadowZNear", "shadowZFar", "shadowFilter", "shadowSnapToTexels",
            "shadowCascadeBlend", "shadowLightSize", "shadowMinVariance", "shadowNormalOffset",
            "shadowPcfRadius", "renderScale", "msaaSamples", "shadowMapSize", "csmCascades",
            "lightProbeStrength", "dofFocusDist", "dofStrength", "dofMaxCoC", "ssaoRadius",
            "ssaoIntensity", "ssaoBias", "ssaoSamples", "ssrMaxSteps", "ssrThickness",
            "ssrMaxDist", "ssrStrength", "bloomThreshold", "bloomStrength", "bloomRadius",
            "volumetricDensity", "volumetricCloudiness", "volumetricHeightFalloff",
            "volumetricNoiseScale", "volumetricAnisotropy", "volumetricMaxDist",
            "volumetricStrength", "volumetricSteps", "volumetricPointLights", "wetnessAmount", "wetnessPuddle",
            "wetnessNoiseScale", "tonemapOperator",
            "comicLevels", "comicEdgeStrength", "comicEdgeThreshold", "comicSaturation",
            "comicInkColor", "autoExposureKey", "autoExposureMinEv",
            "autoExposureMaxEv", "autoExposureSpeedUp", "autoExposureSpeedDown", "vignette", "filmGrain",
            "terrainLayerMaterialId", "wearMaterialMask", "terrainLayerScale", "terrainLayerRockSlope", "terrainLayerMudLevel", "terrainLayerDirt", "terrainLayerDetail", "wearEdge", "wearGrime", "wearMoss", "wearDust", "wearRadius",
            "atmosphereHaze", "atmosphereRayleigh", "atmosphereSunIntensity", "atmosphereSkyExposure", "atmosphereAerialScale", "atmosphereAerialStrength", "atmosphereGroundAltitude", "cloudShadowStrength",
            "vegetationWindStrength", "vegetationWindSpeed", "vegetationWindDirection", "vegetationWindGust",
            "vegetationWindFlutter", "vegetationWindMaterialMask", "impostorDistanceScale"};
}

std::unique_ptr<fuhgl::render::Mesh> defaultShapeResolver(const io::Json& meshSpec) {
    if (meshSpec.type != io::Json::Type::Object) return nullptr;
    const std::string shape = meshSpec.at("shape").asString();
    const fuhgl::math::Vec3 color = vec3Of(meshSpec.at("color"), {1.f, 1.f, 1.f});
    auto mesh = std::make_unique<fuhgl::render::Mesh>();
    if (!mesh->create()) return nullptr;
    if (shape == "box") {
        const fuhgl::math::Vec3 he = vec3Of(meshSpec.at("halfExtents"), {0.5f, 0.5f, 0.5f});
        mesh->setMeshData(fuhgl::render::shapes::boxData(he, color));
        return mesh;
    }
    if (shape == "quad") {
        const float hs = static_cast<float>(meshSpec.at("halfSize").asNumber(0.5));
        mesh->setMeshData(fuhgl::render::shapes::quadData(hs, color));
        return mesh;
    }
    if (isSolidShape(shape)) { // cylinder | cone | torus | csg (FuhGLCore solids)
        fuhgl::render::MeshData md;
        if (!solidMeshDataFromSpec(meshSpec, md)) return nullptr;
        mesh->setMeshData(md);
        return mesh;
    }
    return nullptr;
}

io::Json sceneToJson(const Scene& scene, const MeshSpecFn& specOf) {
    io::Json j;
    j.type = io::Json::Type::Object;
    j.obj["format"] = strJson("fuhglgraphics-scene");
    j.obj["version"] = numJson(1);
    j.obj["root"] = nodeToJson(scene.root(), specOf);
    return j;
}

bool sceneFromJson(Scene& scene, const io::Json& j, const MeshResolver& resolveMesh,
                   std::vector<std::unique_ptr<fuhgl::render::Mesh>>& meshArena,
                   std::string* err, const TextureResolver& resolveTexture) {
    if (j.type != io::Json::Type::Object) {
        if (err) *err = "scene JSON must be an object";
        return false;
    }
    const io::Json* root = j.find("root");
    if (!root || root->type != io::Json::Type::Object) {
        if (err) *err = "scene JSON has no root object";
        return false;
    }
    // rebuild the root in place: drop all children + components first
    Node& r = scene.root();
    r.clearChildren();
    while (r.components().size() > 0) r.detach(r.components().front().get());
    return nodeFromJson(r, *root, resolveMesh, meshArena, err, 0, resolveTexture);
}

bool saveScene(const Scene& scene, const std::string& path, std::string* err) {
    return io::writeJsonFile(path, sceneToJson(scene), err);
}

bool loadScene(Scene& scene, const std::string& path, const MeshResolver& resolveMesh,
               std::vector<std::unique_ptr<fuhgl::render::Mesh>>& meshArena, std::string* err,
               const TextureResolver& resolveTexture) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        if (err) *err = "cannot open " + path;
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    io::Json j;
    if (!io::parseJson(ss.str(), j, err)) return false;
    return sceneFromJson(scene, j, resolveMesh, meshArena, err, resolveTexture);
}

} // namespace fuhglgraphics::scene
