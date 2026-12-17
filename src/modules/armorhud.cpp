#include "pch.h"
#include "core/strcrypt.h"
#include "modules/armorhud.h"
#include "sdk/minecraft.h"
#include "core/jvm_wrapper.h"

ArmorHUD::ArmorHUD() : Module("ArmorHUD", ModuleCategory::RENDER, 0,
    "Shows equipped armor with durability bars.") {
    defineFloat("x","X",4.0f,0,1920,"%.0f");
    defineFloat("y","Y",300.0f,0,1080,"%.0f");
    defineBool("vert","Vertical layout", true);
    addSearchTag("armor"); addSearchTag("durability");
}

void ArmorHUD::onRender() {
    if (!m_enabled) return;
    JNIEnv* env = JvmWrapper::getEnv();
    if (!env) return;
    jobject player = CMinecraft::getPlayer();
    if (!player) return;

    static jmethodID s_getArmorSlots=nullptr; static jclass s_playerCls=nullptr;
    static bool sj=false;
    if (!sj){sj=true;
        s_playerCls=JvmWrapper::findClass(Mappings::Player_Class);
        if (s_playerCls){s_getArmorSlots=env->GetMethodID(s_playerCls,"getArmorSlots","()Ljava/lang/Iterable;");
            if (env->ExceptionCheck()){env->ExceptionClear();s_getArmorSlots=nullptr;}}
    }
    if (!s_getArmorSlots) { env->DeleteLocalRef(player); return; }

    jobject armors=env->CallObjectMethod(player,s_getArmorSlots);
    if (!armors||env->ExceptionCheck()){
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (armors) env->DeleteLocalRef(armors);
        env->DeleteLocalRef(player);
        return;
    }

    static jmethodID s_hover=nullptr,s_getStr=nullptr,s_dmg=nullptr,s_maxDmg=nullptr;
    static bool s2=false;
    if (!s2){s2=true;
        jclass isCls=JvmWrapper::findClass(Mappings::ItemStack_Class);
        jclass cpCls=JvmWrapper::findClass(Mappings::Component_Class);
        if (isCls){
            s_hover=JvmWrapper::getMethodID(isCls,Mappings::ItemStack_getHoverName,Mappings::ItemStack_getHoverName_Sig);
            s_dmg=env->GetMethodID(isCls,"getDamageValue","()I");
            if (env->ExceptionCheck()) { env->ExceptionClear(); s_dmg = nullptr; }
            s_maxDmg=env->GetMethodID(isCls,"getMaxDamage","()I");
            if (env->ExceptionCheck()) { env->ExceptionClear(); s_maxDmg = nullptr; }
        }
        if (cpCls){s_getStr=JvmWrapper::getMethodID(cpCls,Mappings::Component_getString,Mappings::Component_getString_Sig);}
    }

    static jmethodID s_it=nullptr,s_nxt=nullptr,s_hn=nullptr;
    if (!s_it){jclass ic=JvmWrapper::findClass("java/util/Iterator");
        if (ic){s_hn=env->GetMethodID(ic,"hasNext","()Z");s_nxt=env->GetMethodID(ic,"next","()Ljava/lang/Object;");}}
    if (!s_nxt) { env->DeleteLocalRef(armors); env->DeleteLocalRef(player); return; }
    static jmethodID s_iter=nullptr; static jclass s_ic=nullptr;
    if (!s_ic){s_ic=JvmWrapper::findClass("java/lang/Iterable");
        if(s_ic)s_iter=env->GetMethodID(s_ic,"iterator","()Ljava/util/Iterator;");}
    if (!s_iter) { env->DeleteLocalRef(armors); env->DeleteLocalRef(player); return; }
    jobject it=env->CallObjectMethod(armors,s_iter);
    env->DeleteLocalRef(armors);
    if (!it || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (it) env->DeleteLocalRef(it);
        env->DeleteLocalRef(player);
        return;
    }

    float x=m_floatSettings["x"],y=m_floatSettings["y"];
    ImDrawList* dl=ImGui::GetBackgroundDrawList();
    float rowH=16, barW=80; int i=0;

    while (env->CallBooleanMethod(it,s_hn)) {
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        jobject stack=env->CallObjectMethod(it,s_nxt);
        if (!stack||env->ExceptionCheck()){
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (stack) env->DeleteLocalRef(stack);
            continue;
        }
        if (!s_dmg || !s_maxDmg) { env->DeleteLocalRef(stack); continue; }
        jint dmg=env->CallIntMethod(stack,s_dmg);
        jint mx=env->CallIntMethod(stack,s_maxDmg);
        if (env->ExceptionCheck()){env->ExceptionClear();env->DeleteLocalRef(stack);continue;}
        if (mx<=0){env->DeleteLocalRef(stack);continue;}

        // Copy the display name into a std::string and release the JNI chars.
        std::string nm="Armor";
        if (s_hover && s_getStr) {
            jobject hover=env->CallObjectMethod(stack,s_hover);
            if (hover && !env->ExceptionCheck()) {
                jstring js=(jstring)env->CallObjectMethod(hover,s_getStr);
                if (js && !env->ExceptionCheck()) {
                    const char* chars=env->GetStringUTFChars(js,nullptr);
                    if (chars) { nm=chars; env->ReleaseStringUTFChars(js,chars); }
                    env->DeleteLocalRef(js);
                } else {
                    if (env->ExceptionCheck()) env->ExceptionClear();
                    if (js) env->DeleteLocalRef(js);
                }
                env->DeleteLocalRef(hover);
            } else {
                if (env->ExceptionCheck()) env->ExceptionClear();
                if (hover) env->DeleteLocalRef(hover);
            }
        }
        float ratio=1.0f-(float)dmg/(float)mx;
        if (ratio < 0.0f) ratio = 0.0f;
        if (ratio > 1.0f) ratio = 1.0f;
        ImU32 col=(ratio>0.6f)?IM_COL32(80,200,80,220):(ratio>0.3f)?IM_COL32(220,180,40,220):IM_COL32(220,60,60,220);

        float ry=y+i*rowH;
        dl->AddRectFilled(ImVec2(x,ry),ImVec2(x+barW,ry+rowH-2),IM_COL32(0,0,0,140),3);
        dl->AddRectFilled(ImVec2(x,ry+rowH-5),ImVec2(x+barW*ratio,ry+rowH-2),col);
        dl->AddText(ImVec2(x+4,ry),(ImU32)IM_COL32(255,255,255,255),nm.c_str());
        env->DeleteLocalRef(stack); i++;
    }
    env->DeleteLocalRef(it);
    env->DeleteLocalRef(player);
}
