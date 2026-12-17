#include "pch.h"
#include "core/strcrypt.h"
#include "modules/nohurtcam.h"
#include "sdk/minecraft.h"
#include "core/jvm_wrapper.h"
#include "config/mappings.h"

NoHurtCam::NoHurtCam() : Module("NoHurtCam", ModuleCategory::RENDER, 0, "Removes the camera shake when you take damage") {}
void NoHurtCam::onUpdate(JNIEnv* env) {
    if (!m_enabled) return;
    // hurtTime lives on LivingEntity (the local player), not on Minecraft.
    static jfieldID s_hurtTime = nullptr;
    static bool init = false;
    if (!init) {
        init = true;
        jclass livingCls = JvmWrapper::findClass(Mappings::LivingEntity_Class);
        if (livingCls) {
            s_hurtTime = env->GetFieldID(livingCls, Mappings::LivingEntity_hurtTime, Mappings::LivingEntity_hurtTime_Sig);
            if (env->ExceptionCheck()) { env->ExceptionClear(); s_hurtTime = nullptr; }
        }
    }
    if (!s_hurtTime) return;
    jobject player = CMinecraft::getPlayer();
    if (!player) return;
    env->SetIntField(player, s_hurtTime, 0);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(player);
}
