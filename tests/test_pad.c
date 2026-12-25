#define _GNU_SOURCE
#include <assert.h>
#include <math.h>
#include <unistd.h>
#include "../src/runtime_pad.c"

_Thread_local int runtime_ndgi_open; /* runtime_fiber.c */
static int capture;
static int rumble_calls;
static uint16_t rumble_low, rumble_high;
int bbgpu_overlay_captures_input(void) { return capture; }
void bbgpu_mouse_configure(int look) { (void)look; }
int bbgpu_mouse_sample(float *dx, float *dy, uint32_t *buttons, int *wheel) {
    *dx=*dy=0; *buttons=0; *wheel=0;
    return 0;
}
int bbgpu_camera_yaw(float *yaw_degrees, double *age_seconds) { (void)yaw_degrees; (void)age_seconds; return 0; }
void bbgpu_prompts_controller(int device) { (void)device; }
uintptr_t runtime_lookup(const RuntimeExport *table, size_t count, const char *name) {
    (void)table; (void)count; (void)name;
    return 0;
}

static bool SDLCALL rumble(void *userdata, Uint16 low, Uint16 high) {
    (void)userdata;
    ++rumble_calls;
    rumble_low=low;
    rumble_high=high;
    return true;
}

static void set_env(const char *name, const char *value) {
#ifdef _WIN32
    assert(_putenv_s(name,value)==0);
#else
    assert(setenv(name,value,1)==0);
#endif
}

static void inject(const char *path, const char *tokens) {
    FILE *f=fopen(path,"w");
    assert(f);
    fputs(tokens,f);
    fclose(f);
    usleep(25000);
}

/* Holds `key` for 1.6 s and follows the left stick: full deflection, always the same way round
 * (turn: 1 clockwise, -1 counter-clockwise), in steps a game at 30 frames a second can follow. */
static void turn_check(bool *held, SDL_Scancode key, int turn) {
    PadData data;
    held[key]=true;
    assert(pad_read_state(1,&data)==0); /* with a controller, a key counts after 60 ms */
    usleep(80000);
    double last=0, total=0;
    uint64_t started=0, now=0;
    for (int i=0;i<50;++i) {
        assert(pad_read_state(1,&data)==0);
        now=now_us();
        const double x=data.left_x-127.5, y=127.5-data.left_y, angle=atan2(x,y);
        assert(x*x+y*y>126.0*126.0 && x*x+y*y<129.0*129.0);
        if (!i) { started=now; assert(y>70 && x*turn>=-1); /* from the top, the right way */ }
        else {
            const double step=remainder(angle-last,2*M_PI)*turn;
            assert(step>0 && step<M_PI/2);
            total+=step;
        }
        last=angle;
        usleep(33000);
    }
    const double expected=(double)(now-started)*2*M_PI/STICK_CIRCLE_US;
    assert(fabs(total-expected)<0.2 && total>4*M_PI);
    held[key]=false;
    assert(pad_read_state(1,&data)==0);
}

int main(void) {
    char path[]="bbport-pad-test-XXXXXX";
    int fd=mkstemp(path);
    assert(fd>=0);
    close(fd);
    char config[]="bbport-input-test-XXXXXX";
    fd=mkstemp(config);
    assert(fd>=0);
    close(fd);
    inject(config,"pad_vibration=0\npad_vibration_strength=50\n");
    set_env("BB_PAD_FILE",path);
    set_env("BB_PAD_HOST","1");
    set_env("BB_INPUT_CONFIG",config);
    set_env("SDL_VIDEODRIVER","dummy");
    /* Only the virtual test controller is a gamepad, whatever is plugged in. */
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT,"0x1d50/0x6189");
    assert(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMEPAD));
    assert(pad_init()==0 && pad_open(1,0,0,NULL)==1);
    PadData data;
    inject(path,"cross l3 touchpad_left");
    assert(pad_read_state(1,&data)==0);
    assert(input.pad_vibration==0);
    assert(input.pad_vibration_strength==50);
    assert((data.buttons & (BTN_CROSS|BTN_L3|BTN_TOUCHPAD))==(BTN_CROSS|BTN_L3|BTN_TOUCHPAD));
    assert(data.touch_count==1 && data.touches[0].x==480 && data.touches[0].y==471);
    inject(path,"touchpad_right");
    assert(pad_read_state(1,&data)==0 && data.touch_count==1 && data.touches[0].x==1440);
    inject(path,"");
    assert(pad_read_state(1,&data)==0 && data.buttons==0 && data.touch_count==0);

    SDL_VirtualJoystickTouchpadDesc touch={.nfingers=2};
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type=SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes=SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons=SDL_GAMEPAD_BUTTON_COUNT;
    desc.button_mask=(1u<<SDL_GAMEPAD_BUTTON_COUNT)-1;
    desc.axis_mask=(1u<<SDL_GAMEPAD_AXIS_COUNT)-1;
    desc.name="bbport test controller";
    desc.vendor_id=0x1d50;
    desc.product_id=0x6189;
    desc.ntouchpads=1;
    desc.touchpads=&touch;
    desc.Rumble=rumble;
    SDL_JoystickID id=SDL_AttachVirtualJoystick(&desc);
    assert(id!=0);
    SDL_Joystick *joystick=SDL_OpenJoystick(id);
    assert(joystick);
    assert(SDL_SetJoystickVirtualTouchpad(joystick,0,0,true,0.75f,0.5f,1.0f));
    assert(SDL_SetJoystickVirtualTouchpad(joystick,0,1,true,0.25f,1.0f,1.0f));
    assert(SDL_SetJoystickVirtualButton(joystick,SDL_GAMEPAD_BUTTON_TOUCHPAD,true));
    SDL_UpdateJoysticks();
    SDL_UpdateGamepads();
    assert(pad_read_state(1,&data)==0);
    assert(gamepad && data.touch_count==2 && (data.buttons & BTN_TOUCHPAD));
    const uint8_t vibration[]={64,192};
    assert(pad_vibration(1,vibration)==0 && rumble_calls==0);
    input.pad_vibration=1;
    assert(pad_vibration(1,vibration)==0 && rumble_calls==1);
    assert(rumble_low==(64*257+1)/2 && rumble_high==(192*257+1)/2);
    input.pad_vibration_strength=100;
    assert(pad_vibration(1,vibration)==0 && rumble_calls==2);
    assert(rumble_low==64*257 && rumble_high==192*257);
    assert(data.touches[0].x==1439 && data.touches[0].y==471 && data.touches[0].id==0);
    assert(data.touches[1].x==480 && data.touches[1].y==942 && data.touches[1].id==1);
    capture=1;
    assert(pad_read_state(1,&data)==0 && data.touch_count==0 && data.buttons==0);
    capture=0;
    assert(SDL_SetJoystickVirtualTouchpad(joystick,0,0,false,0,0,0));
    assert(SDL_SetJoystickVirtualTouchpad(joystick,0,1,false,0,0,0));
    SDL_UpdateJoysticks();
    SDL_UpdateGamepads();
    assert(pad_read_state(1,&data)==0 && data.touch_count==1 && data.touches[0].x==480);
    /* Linux fork: a second gamepad; pressing a button on it makes it the one the game reads. */
    assert(SDL_SetJoystickVirtualButton(joystick,SDL_GAMEPAD_BUTTON_TOUCHPAD,false));
    assert(SDL_SetJoystickVirtualTouchpad(joystick,0,0,false,0,0,0));
    SDL_VirtualJoystickDesc second=desc;
    second.name="bbport second test controller";
    second.ntouchpads=0;
    second.touchpads=NULL;
    SDL_JoystickID second_id=SDL_AttachVirtualJoystick(&second);
    assert(second_id!=0);
    SDL_Joystick *second_joystick=SDL_OpenJoystick(second_id);
    assert(second_joystick);
    SDL_UpdateJoysticks();
    SDL_UpdateGamepads();
    gamepads_listed_us=0;
    assert(pad_read_state(1,&data)==0 && !(data.buttons & BTN_CROSS) && gamepad_count==2);
    assert(SDL_SetJoystickVirtualButton(second_joystick,SDL_GAMEPAD_BUTTON_SOUTH,true));
    SDL_UpdateJoysticks();
    SDL_UpdateGamepads();
    assert(pad_read_state(1,&data)==0 && (data.buttons & BTN_CROSS));
    assert(gamepad && SDL_GetGamepadID(gamepad)==second_id);
    /* Linux fork: keys, clicks and wheel steps that a desktop layout makes from the controller
     * (issues #66, #75): a press next to a gamepad change is ignored, one on its own counts after
     * BB_KEY_MIRROR_MS (60). The stick counts as a gamepad change. */
    assert(SDL_SetJoystickVirtualButton(second_joystick,SDL_GAMEPAD_BUTTON_SOUTH,false));
    SDL_UpdateJoysticks();
    SDL_UpdateGamepads();
    static bool keys[SDL_SCANCODE_COUNT];
    const uint64_t t=1000000000000ull;
    uint32_t mouse=0;
    int wheel=0;
    const bool *k=keys;
    filter_mirrored_input(gamepad,t,&k,&mouse,&wheel);
    assert(SDL_SetJoystickVirtualAxis(second_joystick,SDL_GAMEPAD_AXIS_LEFTY,30000)); /* stick back */
    SDL_UpdateJoysticks();
    SDL_UpdateGamepads();
    k=keys; filter_mirrored_input(gamepad,t+1000000,&k,&mouse,&wheel);
    keys[SDL_SCANCODE_DOWN]=true; /* the layout's arrow key, 5 ms later */
    k=keys; filter_mirrored_input(gamepad,t+1005000,&k,&mouse,&wheel);
    assert(!k[SDL_SCANCODE_DOWN]);
    k=keys; filter_mirrored_input(gamepad,t+1200000,&k,&mouse,&wheel);
    assert(!k[SDL_SCANCODE_DOWN]); /* held on: still ignored */
    keys[SDL_SCANCODE_DOWN]=false;
    wheel=1; /* the trackpad's wheel step, then the stick returns 10 ms later */
    k=keys; filter_mirrored_input(gamepad,t+1300000,&k,&mouse,&wheel);
    assert(wheel==0);
    assert(SDL_SetJoystickVirtualAxis(second_joystick,SDL_GAMEPAD_AXIS_LEFTY,0));
    SDL_UpdateJoysticks();
    SDL_UpdateGamepads();
    for (uint64_t at=t+1310000; at<=t+1500000; at+=10000) {
        wheel=0; k=keys; filter_mirrored_input(gamepad,at,&k,&mouse,&wheel);
        assert(wheel==0);
    }
    keys[SDL_SCANCODE_W]=true; /* the real keyboard, the controller untouched */
    k=keys; filter_mirrored_input(gamepad,t+3000000,&k,&mouse,&wheel);
    assert(!k[SDL_SCANCODE_W]);
    k=keys; filter_mirrored_input(gamepad,t+3060000,&k,&mouse,&wheel);
    assert(k[SDL_SCANCODE_W]);
    keys[SDL_SCANCODE_W]=false;
    wheel=-1; /* the real wheel */
    k=keys; filter_mirrored_input(gamepad,t+4000000,&k,&mouse,&wheel);
    assert(wheel==0);
    k=keys; filter_mirrored_input(gamepad,t+4060000,&k,&mouse,&wheel);
    assert(wheel==-1);
    wheel=0; k=keys; filter_mirrored_input(gamepad,t+4070000,&k,&mouse,&wheel);
    assert(wheel==0); /* one step, once */
    SDL_CloseJoystick(second_joystick);
    SDL_CloseJoystick(joystick);
    for (int i=0;i<gamepad_count;++i) SDL_CloseGamepad(gamepads[i]);
    gamepad_count=0;
    gamepad=NULL;
    assert(SDL_DetachVirtualJoystick(second_id));
    assert(SDL_DetachVirtualJoystick(id));
    /* Linux fork: the wheel keys (issue #93) take the left stick round while they are held. */
    bool *const held=(bool *)(uintptr_t)SDL_GetKeyboardState(NULL);
    turn_check(held,SDL_SCANCODE_Z,-1);
    turn_check(held,SDL_SCANCODE_X,1);
    held[SDL_SCANCODE_W]=true; /* walking at the same time: the wheel key wins */
    turn_check(held,SDL_SCANCODE_Z,-1);
    held[SDL_SCANCODE_Z]=held[SDL_SCANCODE_X]=true; /* both: neither turns, W still walks */
    usleep(80000);
    assert(pad_read_state(1,&data)==0);
    assert(pad_read_state(1,&data)==0 && data.left_x==128 && data.left_y==0);
    held[SDL_SCANCODE_W]=held[SDL_SCANCODE_Z]=held[SDL_SCANCODE_X]=false;
    assert(pad_read_state(1,&data)==0 && data.left_x==128 && data.left_y==128);
    SDL_Quit();
    unlink(path);
    unlink(config);
    puts("PASS: pad ABI, debug camera chord, left/right clicks, SDL touch, vibration controls, overlay capture, second gamepad, mirrored keys and wheel, wheel turning keys");
}
