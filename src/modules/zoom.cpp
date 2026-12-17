#include "pch.h"
#include "core/strcrypt.h"
#include "modules/zoom.h"
#include "sdk/minecraft.h"
#include "core/jvm_wrapper.h"
#include "config/mappings.h"

namespace {
jfieldID  s_optFov    = nullptr;
jfieldID  s_optsField = nullptr;
jmethodID s_set       = nullptr;
jmethodID s_get       = nullptr;
bool      s_init      = false;

void ensureInit(JNIEnv* env) {
    if (s_init) return;
    s_init = true;

    s_optsField = JvmWrapper::getFieldID(
        JvmWrapper::findClass(Mappings::Minecraft_Class),
        Mappings::MC_options, Mappings::MC_options_Sig);

    jclass optsCls = JvmWrapper::findClass(Mappings::Options_Class);
    if (optsCls) {
        s_optFov = env->GetFieldID(optsCls, Mappings::Options_fov, Mappings::Options_fov_Sig);
        if (env->ExceptionCheck()) { env->ExceptionClear(); s_optFov = nullptr; }
    }
    jclass oi = JvmWrapper::findClass(Mappings::OptionInstance_Class);
    if (oi) {
        s_set = env->GetMethodID(oi, "set", "(Ljava/lang/Object;)V");
        if (env->ExceptionCheck()) { env->ExceptionClear(); s_set = nullptr; }
        s_get = env->GetMethodID(oi, Mappings::OptionInstance_get, Mappings::OptionInstance_get_Sig);
        if (env->ExceptionCheck()) { env->ExceptionClear(); s_get = nullptr; }
    }
}

int readFovOption(JNIEnv* env, jobject fovOpt) {
    if (!fovOpt || !s_get) return -1;
    jobject boxed = env->CallObjectMethod(fovOpt, s_get);
    if (!boxed || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (boxed) env->DeleteLocalRef(boxed);
        return -1;
    }
    int result = -1;
    jclass intCls = env->FindClass("java/lang/Integer");
    if (intCls) {
        jmethodID intValue = env->GetMethodID(intCls, "intValue", "()I");
        if (env->ExceptionCheck()) { env->ExceptionClear(); intValue = nullptr; }
        if (intValue) result = env->CallIntMethod(boxed, intValue);
        if (env->ExceptionCheck()) { env->ExceptionClear(); result = -1; }
        env->DeleteLocalRef(intCls);
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(boxed);
    return result;
}

void setFovOption(JNIEnv* env, jobject fovOpt, int value) {
    if (!fovOpt || !s_set) return;
    jclass intCls = env->FindClass("java/lang/Integer");
    if (!intCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    jmethodID valOf = env->GetStaticMethodID(intCls, "valueOf", "(I)Ljava/lang/Integer;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); valOf = nullptr; }
    if (valOf) {
        jobject v = env->CallStaticObjectMethod(intCls, valOf, (jint)value);
        if (v && !env->ExceptionCheck()) {
            env->CallVoidMethod(fovOpt, s_set, v);
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(v);
        } else {
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (v) env->DeleteLocalRef(v);
        }
    }
    env->DeleteLocalRef(intCls);
}
} // namespace

Zoom::Zoom() : Module("Zoom", ModuleCategory::RENDER, 0, "Zooms your camera in for long-distance viewing") {
    m_floatSettings["factor"] = 30.0f; m_displayNames["factor"] = "Zoom FOV";
}

void Zoom::onEnable() { m_hasOrig = false; }

void Zoom::onDisable() {
    if (!m_hasOrig) return;
    JNIEnv* env = JvmWrapper::getEnv();
    if (!env) return;
    ensureInit(env);
    if (!s_optFov || !s_set || !s_optsField) { m_hasOrig = false; return; }

    jobject mc = CMinecraft::getInstance();
    if (!mc) return;
    jobject opts = env->GetObjectField(mc, s_optsField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(mc); return; }
    env->DeleteLocalRef(mc);
    if (!opts) return;
    jobject fovOpt = env->GetObjectField(opts, s_optFov);
    env->DeleteLocalRef(opts);
    if (env->ExceptionCheck()) { env->ExceptionClear(); if (fovOpt) env->DeleteLocalRef(fovOpt); return; }
    if (fovOpt) {
        setFovOption(env, fovOpt, m_origFov);
        env->DeleteLocalRef(fovOpt);
    }
    m_hasOrig = false;
}

void Zoom::onUpdate(JNIEnv* env) {
    if (!m_enabled) return;
    ensureInit(env);
    if (!s_optFov || !s_set || !s_optsField) return;

    jobject mc = CMinecraft::getInstance();
    if (!mc) return;
    jobject opts = env->GetObjectField(mc, s_optsField);
    if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(mc); return; }
    env->DeleteLocalRef(mc);
    if (!opts) return;
    jobject fovOpt = env->GetObjectField(opts, s_optFov);
    env->DeleteLocalRef(opts);
    if (env->ExceptionCheck()) { env->ExceptionClear(); if (fovOpt) env->DeleteLocalRef(fovOpt); return; }
    if (!fovOpt) return;

    if (!m_hasOrig) {
        int cur = readFovOption(env, fovOpt);
        if (cur > 0) {
            m_origFov = cur;
            m_hasOrig = true;
        }
    }
    int target = (int)m_floatSettings["factor"];
    if (target < 1) target = 1;
    setFovOption(env, fovOpt, target);
    env->DeleteLocalRef(fovOpt);
}
