#include "pch.h"
#include "core/strcrypt.h"
#include "modules/noweather.h"
#include "sdk/minecraft.h"
#include "core/jvm_wrapper.h"
#include "config/mappings.h"

NoWeather::NoWeather() : Module("NoWeather", ModuleCategory::RENDER, 0, "Removes rain and snow from the world") { setTickInterval(10); }
void NoWeather::onUpdate(JNIEnv* env) {
    if (!m_enabled) return;
    static jfieldID s_rain = nullptr, s_thunder = nullptr;
    static jfieldID s_lvlF = nullptr;
    static bool init = false;
    if (!init) {
        init = true;
        s_lvlF = JvmWrapper::getFieldID(
            JvmWrapper::findClass(Mappings::Minecraft_Class),
            Mappings::MC_level, Mappings::MC_level_Sig);
        jobject mc = CMinecraft::getInstance();
        if (mc && s_lvlF) {
            jobject w = env->GetObjectField(mc, s_lvlF);
            if (w && !env->ExceptionCheck()) {
                jclass wc = env->GetObjectClass(w);
                if (wc) {
                    s_rain = env->GetFieldID(wc, "rainLevel", "F");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); s_rain = nullptr; }
                    s_thunder = env->GetFieldID(wc, "thunderLevel", "F");
                    if (env->ExceptionCheck()) { env->ExceptionClear(); s_thunder = nullptr; }
                    env->DeleteLocalRef(wc);
                }
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (w) env->DeleteLocalRef(w);
        }
        if (mc) env->DeleteLocalRef(mc);
    }
    if (!s_lvlF || (!s_rain && !s_thunder)) return;
    jobject mc = CMinecraft::getInstance();
    if (!mc) return;
    jobject w = env->GetObjectField(mc, s_lvlF);
    env->DeleteLocalRef(mc);
    if (env->ExceptionCheck()) { env->ExceptionClear(); if (w) env->DeleteLocalRef(w); return; }
    if (!w) return;
    if (s_rain) env->SetFloatField(w, s_rain, 0);
    if (s_thunder) env->SetFloatField(w, s_thunder, 0);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(w);
}
