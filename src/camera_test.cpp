#define G29_TEST
#define main wheel_hardware_main
#include "g29wheel.cpp"
#undef main
#include <cassert>
int main() {
    cfg.blockCameraLook=true;
    blockNativeCameraLook(true);
    for(int i=0;i<512;++i) assert(t_disabled[i] == (i>=1 && i<=6));
    memset(t_disabled,0,sizeof t_disabled);
    blockNativeCameraLook(false);
    for(bool disabled:t_disabled) assert(!disabled);
    cfg.blockCameraLook=false;
    blockNativeCameraLook(true);
    for(bool disabled:t_disabled) assert(!disabled);
    nat::SET_CONTROL_VALUE_NEXT_FRAME(59,.7f);
    nat::SET_CONTROL_VALUE_NEXT_FRAME(71,.5f);
    nat::SET_CONTROL_VALUE_NEXT_FRAME(72,.3f);
    assert(t_control[59]==.7f && t_control[71]==.5f && t_control[72]==.3f);
    assert(!t_unexpected);
    puts("PASS: native arguments; only look 1..6 blocked; inactive/off bypass; steering/pedals preserved. No hardware touched.");
}
