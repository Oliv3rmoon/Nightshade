#include "radio_input.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#define INPUT_QUEUE_SIZE 64U
#define PAD_SAMPLE_SIZE 120U
#define PAD_SAMPLE_CAPACITY 64
#define PAD_BUTTON_INTERCEPTED UINT32_C(0x80000000)
/* Left stick offsets from its centre, out of 128. A direction begins at STICK_PRESS (the mark the
   launcher has always used) and is held until the offset drops below STICK_RELEASE. The gap between
   the two marks soaks up sensor noise and small hand movement, so one push is one step. */
#define STICK_PRESS 65
#define STICK_RELEASE 40
#define STICK_REPEAT_DELAY_MS UINT64_C(350)
#define STICK_REPEAT_MS UINT64_C(110)
#define MAX_PLAYERS 4U
#define USER_SCAN_MS UINT64_C(500)

typedef struct {
    uint32_t button;
    radio_input_key_t key;
} button_map_t;

/* Signed-in users; unused entries are -1. */
typedef struct {
    int32_t user_id[4];
} login_user_list_t;

extern int scePadInit(void);
extern int scePadOpen(int32_t user_id, int32_t port_type, int32_t index,
                      const void * param);
extern int scePadClose(int32_t handle);
typedef struct { uint8_t large_motor; uint8_t small_motor; } pad_vibration_t;
extern int scePadSetVibration(int32_t handle, const pad_vibration_t * vibration);
extern int scePadSetVibrationMode(int32_t handle, int32_t mode);
extern int scePadRead(int32_t handle, void * data, int32_t num);
extern int scePadReadState(int32_t handle, void * data);
extern int scePadGetHandle(int32_t user_id, int32_t port_type, int32_t index);
extern int sceUserServiceGetLoginUserIdList(login_user_list_t * list);
extern int sceUserServiceInitialize(void * init_params);
extern int sceUserServiceGetInitialUser(int32_t * user_id);
extern int sceUserServiceTerminate(void);

static const button_map_t buttons[] = {
    {UINT32_C(0x00004000), RADIO_INPUT_CROSS},
    {UINT32_C(0x00002000), RADIO_INPUT_CIRCLE},
    {UINT32_C(0x00008000), RADIO_INPUT_SQUARE},
    {UINT32_C(0x00001000), RADIO_INPUT_TRIANGLE},
    {UINT32_C(0x00000008), RADIO_INPUT_OPTIONS},
    {UINT32_C(0x00000400), RADIO_INPUT_L1},
    {UINT32_C(0x00000800), RADIO_INPUT_R1},
    {UINT32_C(0x00000010), RADIO_INPUT_UP},
    {UINT32_C(0x00000040), RADIO_INPUT_DOWN},
    {UINT32_C(0x00000080), RADIO_INPUT_LEFT},
    {UINT32_C(0x00000020), RADIO_INPUT_RIGHT},
};

static radio_input_event_t queue[INPUT_QUEUE_SIZE];
static unsigned char samples[PAD_SAMPLE_CAPACITY][PAD_SAMPLE_SIZE];
static unsigned queue_read;
static unsigned queue_write;
static uint32_t button_state;
static int analog_key = -1;
static uint64_t analog_repeat_at;
/* A held L1 or R1 repeats like the stick (the Game files browser pages with them). */
static int shoulder_key = -1;
static uint64_t shoulder_repeat_at;
/* So does a held D-pad direction: the last one pressed. */
static int dpad_key = -1;
static uint64_t dpad_repeat_at;
static int32_t pad_handle = -1;
/* A vibration started by radio_input_pulse: when it ends (0: none runs). */
static uint64_t pulse_ends_at;
static bool pulse_mode_set;
#define PULSE_MILLISECONDS 350u
static bool owns_user_service;
/* Every signed-in user's controller, for the home screen's controller display. Player 1 (slot 0)
   drives the menu; the other slots only tell whether their controller is connected. */
static int32_t player_user[MAX_PLAYERS] = {-1, -1, -1, -1};
static int32_t player_handle[MAX_PLAYERS] = {-1, -1, -1, -1};
static unsigned connected_players;
static uint64_t user_scan_at;

static uint64_t monotonic_milliseconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * UINT64_C(1000) + (uint64_t)now.tv_nsec / UINT64_C(1000000);
}

static bool is_direction(radio_input_key_t key)
{
    return key == RADIO_INPUT_UP || key == RADIO_INPUT_DOWN ||
        key == RADIO_INPUT_LEFT || key == RADIO_INPUT_RIGHT;
}

/* The direction the stick at (x, y) gives, while `held` (-1: none) is the one it gave last. */
static int stick_direction(uint8_t x, uint8_t y, int held)
{
    const int horizontal = (int)x - 128;
    const int vertical = (int)y - 128;
    const int horizontal_size = horizontal < 0 ? -horizontal : horizontal;
    const int vertical_size = vertical < 0 ? -vertical : vertical;
    if(held >= 0) {
        /* How far out the stick still is toward the held direction, and along the other axis. */
        const bool held_horizontal = held == RADIO_INPUT_LEFT || held == RADIO_INPUT_RIGHT;
        const int toward = held == RADIO_INPUT_LEFT ? -horizontal : held == RADIO_INPUT_RIGHT ? horizontal :
            held == RADIO_INPUT_UP ? -vertical : vertical;
        const int across = held_horizontal ? vertical_size : horizontal_size;
        /* It stays until the stick comes back inside the release mark, or the other axis is out
           twice as far: a push near the diagonal keeps the one direction it started as. */
        if(toward >= STICK_RELEASE && across <= 2 * toward) return held;
    }
    if(horizontal_size < STICK_PRESS && vertical_size < STICK_PRESS) return -1;
    /* Only the stronger axis counts. */
    if(horizontal_size > vertical_size)
        return horizontal < 0 ? RADIO_INPUT_LEFT : RADIO_INPUT_RIGHT;
    return vertical < 0 ? RADIO_INPUT_UP : RADIO_INPUT_DOWN;
}

/* Whether a held key repeats at `now`. Repeats fall on a fixed grid anchored at the key's press:
   press + STICK_REPEAT_DELAY_MS, then every STICK_REPEAT_MS. `repeat_at` is the next grid point;
   a poll that arrives after several grid points sends a single repeat and moves `repeat_at` to the
   first grid point still ahead, so frame timing never moves the grid. */
static bool repeat_due(uint64_t * repeat_at, uint64_t now)
{
    if(now < *repeat_at) return false;
    *repeat_at += ((now - *repeat_at) / STICK_REPEAT_MS + 1U) * STICK_REPEAT_MS;
    return true;
}

static void queue_push(radio_input_key_t key, bool pressed)
{
    const unsigned next = (queue_write + 1U) % INPUT_QUEUE_SIZE;
    if(next == queue_read) {
        /* ponytail: bounded input; discard the oldest event instead of allocating. */
        queue_read = (queue_read + 1U) % INPUT_QUEUE_SIZE;
    }
    queue[queue_write] = (radio_input_event_t){key, pressed};
    queue_write = next;
}

static void process_sample(const unsigned char * sample)
{
    uint32_t current;
    memcpy(&current, sample, sizeof(current));
    const bool neutral = sample[76] == 0 ||
        (current & PAD_BUTTON_INTERCEPTED) != 0;
    if(neutral) current = 0;

    const uint32_t changed = button_state ^ current;
    for(unsigned i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
        if((changed & buttons[i].button) != 0) {
            const bool down = (current & buttons[i].button) != 0;
            queue_push(buttons[i].key, down);
            if(buttons[i].key == RADIO_INPUT_L1 || buttons[i].key == RADIO_INPUT_R1) {
                if(down) {
                    shoulder_key = buttons[i].key;
                    shoulder_repeat_at = monotonic_milliseconds() + STICK_REPEAT_DELAY_MS;
                } else if(shoulder_key == (int)buttons[i].key) {
                    shoulder_key = -1;
                }
            }
            if(is_direction(buttons[i].key)) {
                if(down) {
                    dpad_key = buttons[i].key;
                    dpad_repeat_at = monotonic_milliseconds() + STICK_REPEAT_DELAY_MS;
                } else if(dpad_key == (int)buttons[i].key) {
                    dpad_key = -1;
                }
            }
        }
    }
    button_state = current;

    int current_analog = neutral ? -1 : stick_direction(sample[4], sample[5], analog_key);
    if(current_analog != analog_key) {
        if(analog_key >= 0) queue_push((radio_input_key_t)analog_key, false);
        analog_key = current_analog;
        if(analog_key >= 0) {
            queue_push((radio_input_key_t)analog_key, true);
            analog_repeat_at = monotonic_milliseconds() + STICK_REPEAT_DELAY_MS;
        }
    }
}

static void close_player(unsigned player)
{
    if(player > 0 && player_handle[player] >= 0) scePadClose(player_handle[player]);
    player_handle[player] = -1;
    player_user[player] = -1;
    connected_players &= ~(1U << player);
}

/* Players 2-4 follow the signed-in users: one leaves when their user signs out, and a new user
   takes the first free slot. */
static void scan_users(void)
{
    login_user_list_t list = {{-1, -1, -1, -1}};
    if(sceUserServiceGetLoginUserIdList(&list) < 0) return;
    for(unsigned player = 1; player < MAX_PLAYERS; ++player) {
        if(player_handle[player] < 0) continue;
        bool signed_in = false;
        for(unsigned i = 0; i < 4; ++i) signed_in |= list.user_id[i] == player_user[player];
        if(!signed_in) close_player(player);
    }
    for(unsigned i = 0; i < 4; ++i) {
        const int32_t user = list.user_id[i];
        if(user < 0) continue;
        bool known = false;
        for(unsigned player = 0; player < MAX_PLAYERS; ++player)
            known |= player_handle[player] >= 0 && player_user[player] == user;
        if(known) continue;
        for(unsigned player = 1; player < MAX_PLAYERS; ++player) {
            if(player_handle[player] >= 0) continue;
            int32_t handle = scePadOpen(user, 0, 0, NULL);
            /* A handle this process already holds for the user is reused. */
            if(handle < 0) handle = scePadGetHandle(user, 0, 0);
            if(handle >= 0) {
                player_user[player] = user;
                player_handle[player] = handle;
            }
            break;
        }
    }
}

static void poll_players(void)
{
    const uint64_t now = monotonic_milliseconds();
    if(now >= user_scan_at) {
        user_scan_at = now + USER_SCAN_MS;
        scan_users();
    }
    for(unsigned player = 0; player < MAX_PLAYERS; ++player) {
        unsigned char state[PAD_SAMPLE_SIZE];
        if(player_handle[player] < 0) continue;
        memset(state, 0, sizeof(state));
        if(scePadReadState(player_handle[player], state) == 0 && state[76] != 0)
            connected_players |= 1U << player;
        else
            connected_players &= ~(1U << player);
    }
}

#ifdef EDEN_DEV_ROM_ID
void radio_input_development_sample(const void * sample)
{
    if(sample) process_sample(sample);
}
#endif

bool radio_input_init(void)
{
    const int user_init = sceUserServiceInitialize(NULL);
    owns_user_service = user_init == 0;

    int32_t user_id = -1;
    if(sceUserServiceGetInitialUser(&user_id) < 0 || scePadInit() < 0) {
        radio_input_shutdown();
        return false;
    }
    pad_handle = scePadOpen(user_id, 0, 0, NULL);
    if(pad_handle < 0) {
        radio_input_shutdown();
        return false;
    }
    queue_read = queue_write = 0;
    button_state = 0;
    analog_key = -1;
    analog_repeat_at = 0;
    shoulder_key = -1;
    dpad_key = -1;
    player_user[0] = user_id;
    player_handle[0] = pad_handle;
    connected_players = 0;
    user_scan_at = 0;
    return true;
}

static void pulse_stop(void)
{
    const pad_vibration_t still = {0, 0};
    if(pulse_ends_at != 0 && pad_handle >= 0) scePadSetVibration(pad_handle, &still);
    pulse_ends_at = 0;
}

void radio_input_pulse(unsigned percent)
{
    if(pad_handle < 0 || percent == 0) return;
    if(percent > 100) percent = 100;
    /* The two-motor mode the games use (headless/pad.cpp): 2 is the compatible mode. */
    if(!pulse_mode_set) pulse_mode_set = scePadSetVibrationMode(pad_handle, 2) == 0;
    /* Both motors, as a game's strong rumble drives them, scaled as the setting scales a game's. */
    const pad_vibration_t pulse = {(uint8_t)(255u * percent / 100u), (uint8_t)(160u * percent / 100u)};
    if(scePadSetVibration(pad_handle, &pulse) == 0) pulse_ends_at = monotonic_milliseconds() + PULSE_MILLISECONDS;
}

void radio_input_poll(void)
{
    if(pad_handle < 0) return;
    if(pulse_ends_at != 0 && monotonic_milliseconds() >= pulse_ends_at) pulse_stop();
    const int count = scePadRead(pad_handle, samples, PAD_SAMPLE_CAPACITY);
    for(int i = 0; i < count; ++i) process_sample(samples[i]);
    poll_players();
    const uint64_t now = monotonic_milliseconds();
    if(analog_key >= 0 && repeat_due(&analog_repeat_at, now))
        queue_push((radio_input_key_t)analog_key, true);
    if(shoulder_key >= 0 && repeat_due(&shoulder_repeat_at, now))
        queue_push((radio_input_key_t)shoulder_key, true);
    if(dpad_key >= 0 && repeat_due(&dpad_repeat_at, now))
        queue_push((radio_input_key_t)dpad_key, true);
}

bool radio_input_next(radio_input_event_t * event)
{
    if(event == NULL || queue_read == queue_write) return false;
    *event = queue[queue_read];
    queue_read = (queue_read + 1U) % INPUT_QUEUE_SIZE;
    return true;
}

unsigned radio_input_controllers(void)
{
    return connected_players;
}

bool radio_input_pressed(radio_input_key_t key)
{
    if(key < 0 || key >= RADIO_INPUT_COUNT) return false;
    for(unsigned i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
        if(buttons[i].key == key) return (button_state & buttons[i].button) != 0;
    }
    return false;
}

void radio_input_shutdown(void)
{
    pulse_stop();
    for(unsigned player = 1; player < MAX_PLAYERS; ++player) close_player(player);
    close_player(0);
    if(pad_handle >= 0) {
        scePadClose(pad_handle);
        pad_handle = -1;
    }
    if(owns_user_service) {
        sceUserServiceTerminate();
        owns_user_service = false;
    }
    queue_read = queue_write = 0;
    button_state = 0;
    analog_key = -1;
    analog_repeat_at = 0;
    shoulder_key = -1;
    dpad_key = -1;
}
