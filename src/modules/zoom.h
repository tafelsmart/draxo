#pragma once
#include "modules/module.h"
class Zoom : public Module {
public:
    Zoom();
    void onEnable() override;
    void onDisable() override;
    void onUpdate(JNIEnv* env) override;
private:
    int  m_origFov = -1;      // user's FOV saved before zooming
    bool m_hasOrig = false;
};
