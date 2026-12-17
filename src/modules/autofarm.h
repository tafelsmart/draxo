#pragma once
#include "modules/module.h"
class AutoFarm : public Module {
public:     AutoFarm(); void onUpdate(JNIEnv* env) override; void onRender() override; void onDisable() override;
private: long long m_last=0; bool m_clickDown=false;
};
