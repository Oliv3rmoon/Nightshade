// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Host check of the launcher's controller input (radio_input.c): the left stick steps once per
// push, a held direction repeats on a steady beat set by its first press, and the D-pad and the
// shoulder buttons keep the same beat. The PS5 pad and user calls are stubbed, and the clock is the
// check's own, so every frame happens at a millisecond the check chooses.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static uint64_t check_now;

static int check_clock(clockid_t clock, struct timespec * now)
{
    (void)clock;
    now->tv_sec = (time_t)(check_now / UINT64_C(1000));
    now->tv_nsec = (long)(check_now % UINT64_C(1000)) * 1000000L;
    return 0;
}

#define clock_gettime(clock, now) check_clock(clock, now)
#include "radio_input.c"
#undef clock_gettime

#define CHECK_USER 1
#define CHECK_HANDLE 7
/* A second signed-in user (player 2), whose pad holds Down and the stick down the whole time. */
#define OTHER_USER 2
#define OTHER_HANDLE 8
#define BUTTON_DOWN UINT32_C(0x00000040)
#define BUTTON_L1 UINT32_C(0x00000400)
#define BUTTON_R1 UINT32_C(0x00000800)

static bool other_signed_in;

static void other_sample(void * data)
{
    unsigned char * bytes = data;
    const uint32_t buttons = BUTTON_DOWN;
    memset(bytes, 0, PAD_SAMPLE_SIZE);
    memcpy(bytes, &buttons, sizeof(buttons));
    bytes[4] = 128;
    bytes[5] = 255;
    bytes[76] = 1;
}

/* What the next scePadRead hands over. */
static unsigned char pending[PAD_SAMPLE_CAPACITY][PAD_SAMPLE_SIZE];
static int pending_count;

int scePadInit(void) { return 0; }
int scePadOpen(int32_t user_id, int32_t port_type, int32_t index, const void * param)
{
    (void)port_type; (void)index; (void)param;
    return user_id == CHECK_USER ? CHECK_HANDLE :
        user_id == OTHER_USER && other_signed_in ? OTHER_HANDLE : -1;
}
int scePadClose(int32_t handle) { (void)handle; return 0; }
int scePadSetVibration(int32_t handle, const pad_vibration_t * vibration)
{
    (void)handle; (void)vibration;
    return 0;
}
int scePadSetVibrationMode(int32_t handle, int32_t mode) { (void)handle; (void)mode; return 0; }
int scePadRead(int32_t handle, void * data, int32_t num)
{
    if(handle == OTHER_HANDLE && other_signed_in && num > 0) {
        other_sample(data);
        return 1;
    }
    if(handle != CHECK_HANDLE) return -1;
    const int count = pending_count < num ? pending_count : num;
    memcpy(data, pending, (size_t)count * PAD_SAMPLE_SIZE);
    pending_count = 0;
    return count;
}
int scePadReadState(int32_t handle, void * data)
{
    if(handle == OTHER_HANDLE && other_signed_in) {
        other_sample(data);
        return 0;
    }
    memset(data, 0, PAD_SAMPLE_SIZE);
    ((unsigned char *)data)[76] = 1;
    return 0;
}
int scePadGetHandle(int32_t user_id, int32_t port_type, int32_t index)
{
    (void)user_id; (void)port_type; (void)index;
    return -1;
}
int sceUserServiceGetLoginUserIdList(login_user_list_t * list)
{
    list->user_id[0] = CHECK_USER;
    list->user_id[1] = other_signed_in ? OTHER_USER : -1;
    list->user_id[2] = list->user_id[3] = -1;
    return 0;
}
int sceUserServiceInitialize(void * init_params) { (void)init_params; return 0; }
int sceUserServiceGetInitialUser(int32_t * user_id) { *user_id = CHECK_USER; return 0; }
int sceUserServiceTerminate(void) { return 0; }

typedef struct {
    radio_input_key_t key;
    bool pressed;
    uint64_t at;
} logged_event_t;

#define LOG_CAPACITY 1024
static logged_event_t events[LOG_CAPACITY];
static unsigned event_count;
static unsigned failures;

static void expect(bool ok, const char * scenario, const char * what)
{
    if(ok) return;
    ++failures;
    printf("FAIL %s: %s\n", scenario, what);
}

/* A connected pad's sample: the buttons held and the left stick, as offsets from its middle
   (-128 left/up to 127 right/down). */
static void sample(uint32_t buttons, int x, int y)
{
    if(pending_count == PAD_SAMPLE_CAPACITY) return;
    unsigned char * data = pending[pending_count++];
    memset(data, 0, PAD_SAMPLE_SIZE);
    memcpy(data, &buttons, sizeof(buttons));
    data[4] = (unsigned char)(128 + x);
    data[5] = (unsigned char)(128 + y);
    data[76] = 1;
}

/* One launcher frame at `at` milliseconds: poll, then take every event it queued. */
static void frame(uint64_t at)
{
    check_now = at;
    radio_input_poll();
    radio_input_event_t event;
    while(radio_input_next(&event)) {
        if(event_count < LOG_CAPACITY) events[event_count++] = (logged_event_t){event.key, event.pressed, at};
    }
}

static void start(uint64_t at)
{
    radio_input_shutdown();
    check_now = at;
    pending_count = 0;
    if(!radio_input_init()) {
        printf("FAIL setup: radio_input_init\n");
        ++failures;
    }
    event_count = 0;
}

static unsigned presses(int key, uint64_t from, uint64_t to)
{
    unsigned count = 0;
    for(unsigned i = 0; i < event_count; ++i) {
        if(events[i].pressed && (key < 0 || events[i].key == (radio_input_key_t)key) &&
           events[i].at >= from && events[i].at <= to)
            ++count;
    }
    return count;
}

/* (1) A push held right at the press mark (65/128, as before the change): the samples cross it
   again and again, several per frame, and the push is still one step (it ends before the first
   repeat is due). */
static void check_hover(const char * scenario, radio_input_key_t key, int along_x, int sign)
{
    static const int ramp[] = {10, 30, 50, 59, 63, 67};
    static const int hover[] = {67, 63, 71, 60, 65, 64, 69, 59, 66, 62, 68, 61};
    char what[160];
    const uint64_t t0 = 1000;
    start(t0);
    for(unsigned i = 0; i < sizeof(ramp) / sizeof(ramp[0]); ++i)
        sample(0, along_x ? sign * ramp[i] : 0, along_x ? 0 : sign * ramp[i]);
    frame(t0);
    uint64_t at = t0;
    for(unsigned f = 0; f < 20; ++f) {
        at += 16;
        for(unsigned s = 0; s < 4; ++s) {
            const int v = sign * hover[(f * 4U + s) % (sizeof(hover) / sizeof(hover[0]))];
            sample(0, along_x ? v : 0, along_x ? 0 : v);
        }
        frame(at);
    }
    at += 16;
    sample(0, 0, 0);
    frame(at);
    const unsigned steps = presses(-1, 0, UINT64_MAX), own = presses((int)key, 0, UINT64_MAX);
    snprintf(what, sizeof(what), "a push hovering around 65/128 for %llu ms gave %u steps (%u of them the "
             "pushed direction), want exactly 1", (unsigned long long)(at - t0), steps, own);
    expect(steps == 1 && own == 1, scenario, what);
}

/* (1) The press mark is where it always was: 64 from the centre is no step, 65 is one, every way. */
static void check_press_mark(void)
{
    static const struct { int x, y; radio_input_key_t key; } ways[] = {
        {1, 0, RADIO_INPUT_RIGHT}, {-1, 0, RADIO_INPUT_LEFT}, {0, -1, RADIO_INPUT_UP}, {0, 1, RADIO_INPUT_DOWN},
    };
    char what[160];
    for(unsigned i = 0; i < sizeof(ways) / sizeof(ways[0]); ++i) {
        start(3000);
        sample(0, ways[i].x * 64, ways[i].y * 64);
        frame(3000);
        const unsigned at_64 = presses(-1, 0, UINT64_MAX);
        sample(0, ways[i].x * 65, ways[i].y * 65);
        frame(3016);
        const unsigned at_65 = presses((int)ways[i].key, 3016, 3016);
        snprintf(what, sizeof(what), "direction %d: 64 from the centre gave %u steps and 65 gave %u, want 0 and 1",
                 (int)ways[i].key, at_64, at_65);
        expect(at_64 == 0 && at_65 == 1 && presses(-1, 0, UINT64_MAX) == 1, "press mark", what);
    }
}

/* (3) The frames of a held direction from `t0` to `end` (each with one sample of what is held), with
   the step between frames taken from `gaps` in turn; a gap of 0 is the long frame `stall`. Each
   repeat must come in the first frame at or after its beat (t0 + delay + k * interval), and no frame
   may give more than one. */
static void check_beat(const char * scenario, uint32_t buttons, int x, int y, radio_input_key_t key,
                       const unsigned * gaps, unsigned gap_count, uint64_t stall)
{
    enum { MAX_FRAMES = 512 };
    static uint64_t frames[MAX_FRAMES];
    char what[200];
    const uint64_t t0 = 20000, end = t0 + 2400;
    unsigned frame_count = 0;
    start(t0 - 32);
    sample(0, 0, 0);
    frame(t0 - 32);
    event_count = 0;
    uint64_t at = t0;
    for(unsigned i = 0; at <= end && frame_count < MAX_FRAMES; ++i) {
        /* A little noise on the other axis and on the held one, as a real thumb gives. */
        const int wobble = (int)(i % 5U) - 2;
        sample(buttons, x == 0 ? wobble : x - (x > 0 ? (int)(i % 3U) : -(int)(i % 3U)),
               y == 0 ? wobble : y - (y > 0 ? (int)(i % 3U) : -(int)(i % 3U)));
        frame(at);
        frames[frame_count++] = at;
        const unsigned gap = gaps[i % gap_count];
        at += gap == 0 ? stall : gap;
    }

    expect(presses((int)key, t0, t0) == 1, scenario, "the first press was not a step in its own frame");
    unsigned repeat = 0;
    bool reported = false;
    for(uint64_t beat = t0 + STICK_REPEAT_DELAY_MS; beat <= frames[frame_count - 1]; beat += STICK_REPEAT_MS) {
        unsigned f = 0;
        while(frames[f] < beat) ++f;
        /* Beats a long frame swallowed give one repeat in that frame, not one each. */
        if(repeat > 0 && f > 0 && beat - STICK_REPEAT_MS > frames[f - 1]) continue;
        ++repeat;
        const unsigned got = presses((int)key, frames[f], frames[f]);
        if(got != 1 && !reported) {
            snprintf(what, sizeof(what), "repeat %u is due at %llu ms (press + %llu), so in the frame at "
                     "%llu ms; that frame gave %u", repeat, (unsigned long long)beat,
                     (unsigned long long)(beat - t0), (unsigned long long)frames[f], got);
            expect(false, scenario, what);
            reported = true;
        }
    }
    const unsigned total = presses((int)key, t0, end + stall);
    if(total != repeat + 1 && !reported) {
        snprintf(what, sizeof(what), "%u steps for 1 press and %u beats", total, repeat);
        expect(false, scenario, what);
    }
    expect(presses(-1, t0, end + stall) == total, scenario, "a held direction gave another key");
    for(unsigned f = 0; f < frame_count; ++f) {
        if(presses((int)key, frames[f], frames[f]) > 1) {
            snprintf(what, sizeof(what), "the frame at %llu ms gave %u steps at once",
                     (unsigned long long)frames[f], presses((int)key, frames[f], frames[f]));
            expect(false, scenario, what);
            break;
        }
    }
}

/* (2) A push straight between two directions, the two axes taking turns at being the stronger. */
static void check_diagonal(void)
{
    const char * scenario = "diagonal";
    char what[160];
    const uint64_t t0 = 40000;
    start(t0);
    uint64_t at = t0;
    for(unsigned f = 0; f < 20; ++f, at += 16) {
        for(unsigned s = 0; s < 4; ++s) {
            const int a = 88 + (int)((f + s) % 4U), b = 88 + (int)((f + s + 2U) % 4U);
            sample(0, a, b);
        }
        frame(at);
    }
    sample(0, 0, 0);
    frame(at);
    radio_input_key_t first = RADIO_INPUT_COUNT;
    bool one_key = true;
    for(unsigned i = 0; i < event_count; ++i) {
        if(first == RADIO_INPUT_COUNT) first = events[i].key;
        one_key &= events[i].key == first;
    }
    snprintf(what, sizeof(what), "a diagonal push held %llu ms gave %u steps over %s, want 1 step of one "
             "direction", (unsigned long long)(at - t0), presses(-1, 0, UINT64_MAX), one_key ? "one key" : "two keys");
    expect(one_key && presses(-1, 0, UINT64_MAX) == 1 &&
           (first == RADIO_INPUT_RIGHT || first == RADIO_INPUT_DOWN), scenario, what);

    /* Off straight, the stronger axis is the direction. */
    start(t0 + 1000);
    sample(0, 100, 70);
    frame(t0 + 1000);
    expect(event_count == 1 && events[0].key == RADIO_INPUT_RIGHT && events[0].pressed, scenario,
           "(100, 70) was not a single Right");
    start(t0 + 2000);
    sample(0, -60, -110);
    frame(t0 + 2000);
    expect(event_count == 1 && events[0].key == RADIO_INPUT_UP && events[0].pressed, scenario,
           "(-60, -110) was not a single Up");

    /* Turning the stick from Right round to Down lets go of Right and steps Down once. */
    start(t0 + 3000);
    sample(0, 127, 0);
    frame(t0 + 3000);
    sample(0, 90, 90);
    frame(t0 + 3016);
    sample(0, 20, 127);
    frame(t0 + 3032);
    expect(presses(RADIO_INPUT_RIGHT, 0, UINT64_MAX) == 1 && presses(RADIO_INPUT_DOWN, 0, UINT64_MAX) == 1 &&
           presses(-1, 0, UINT64_MAX) == 2, scenario, "turning from Right to Down was not one Right, then one Down");

    /* Down pushed well past Right, with Right not yet let go: Down wins. */
    start(t0 + 4000);
    sample(0, 127, 0);
    frame(t0 + 4000);
    sample(0, 50, 120);
    frame(t0 + 4016);
    expect(presses(RADIO_INPUT_DOWN, t0 + 4016, t0 + 4016) == 1 && presses(-1, 0, UINT64_MAX) == 2, scenario,
           "(50, 120) after Right was not a step Down");

    /* Flicked from full Right to full Left in one sample: Right ends and Left steps once. */
    start(t0 + 5000);
    sample(0, 127, 0);
    frame(t0 + 5000);
    sample(0, -127, 0);
    frame(t0 + 5016);
    snprintf(what, sizeof(what), "(127, 0) then (-127, 0) gave %u Left steps in the second frame and %u steps "
             "in all, want 1 and 2", presses(RADIO_INPUT_LEFT, t0 + 5016, t0 + 5016), presses(-1, 0, UINT64_MAX));
    expect(presses(RADIO_INPUT_LEFT, t0 + 5016, t0 + 5016) == 1 && presses(-1, 0, UINT64_MAX) == 2, scenario, what);
}

/* (4) Letting go and pushing again steps at once, and the new push sets its own beat. */
static void check_repush(const char * scenario, uint32_t buttons, int x, radio_input_key_t key)
{
    char what[160];
    const uint64_t t0 = 60000;
    start(t0);
    uint64_t at = t0;
    for(; at < t0 + 500; at += 16) {
        sample(buttons, x, 0);
        frame(at);
    }
    sample(0, 0, 0);
    frame(at);
    const unsigned before = presses((int)key, t0, at);
    at += 16;
    const uint64_t again = at;
    sample(buttons, x, 0);
    frame(again);
    snprintf(what, sizeof(what), "pushing again 16 ms after letting go gave %u steps in that frame, want 1",
             presses((int)key, again, again));
    expect(presses((int)key, again, again) == 1, scenario, what);
    uint64_t first_repeat = 0;
    for(at += 16; at < again + 600; at += 16) {
        sample(buttons, x, 0);
        frame(at);
        if(first_repeat == 0 && presses((int)key, at, at) > 0) first_repeat = at;
    }
    uint64_t want = again + STICK_REPEAT_DELAY_MS;
    while((want - again) % 16U != 0) ++want;
    snprintf(what, sizeof(what), "after the new push the first repeat came at press + %llu ms, want + %llu",
             (unsigned long long)(first_repeat - again), (unsigned long long)(want - again));
    expect(first_repeat == want, scenario, what);
    expect(before == 3, scenario, "a 500 ms hold before letting go was not 1 press and 2 repeats");

    /* Let go and push again within one poll's samples: still a step. */
    if(buttons == 0) {
        start(t0 + 2000);
        sample(0, 127, 0);
        frame(t0 + 2000);
        sample(0, 30, 0);
        sample(0, 0, 0);
        sample(0, 127, 0);
        frame(t0 + 2016);
        expect(presses((int)key, t0 + 2016, t0 + 2016) == 1, scenario,
               "letting go and pushing again between two frames was not a step");
    }
}

/* (5) Only player 1 drives the menu: a second signed-in user holding Down on their pad gives no
   events, though their controller shows as connected. */
static void check_player_two(void)
{
    const char * scenario = "player 2";
    char what[160];
    const uint64_t t0 = 80000;
    other_signed_in = true;
    start(t0);
    for(uint64_t at = t0; at <= t0 + 1200; at += 16) {
        sample(0, 0, 0);
        frame(at);
    }
    snprintf(what, sizeof(what), "player 2 holding Down gave %u events (connected players 0x%x), want none "
             "with 0x3 connected", event_count, radio_input_controllers());
    expect(event_count == 0 && radio_input_controllers() == 3U, scenario, what);
    radio_input_shutdown();
    other_signed_in = false;
}

int main(void)
{
    /* Irregular frame times: 60 Hz with jitter, dropped frames and a few short ones. */
    static const unsigned irregular[] = {16, 17, 33, 8, 16, 25, 16, 50, 3, 16, 16, 41, 12, 16, 70, 16, 9, 16, 16, 16, 21, 1};
    static const unsigned steady[] = {16};

    check_hover("hover right", RADIO_INPUT_RIGHT, 1, 1);
    check_hover("hover left", RADIO_INPUT_LEFT, 1, -1);
    check_hover("hover up", RADIO_INPUT_UP, 0, -1);
    check_hover("hover down", RADIO_INPUT_DOWN, 0, 1);
    check_press_mark();

    check_beat("beat stick, steady frames", 0, 127, 0, RADIO_INPUT_RIGHT, steady, 1, 0);
    check_beat("beat stick, irregular frames", 0, 127, 0, RADIO_INPUT_RIGHT, irregular,
               sizeof(irregular) / sizeof(irregular[0]), 0);
    check_beat("beat stick left, irregular frames", 0, -127, 0, RADIO_INPUT_LEFT, irregular + 3,
               sizeof(irregular) / sizeof(irregular[0]) - 3, 0);
    /* (5) The D-pad and the shoulder buttons keep the same beat. */
    check_beat("beat D-pad, irregular frames", BUTTON_DOWN, 0, 0, RADIO_INPUT_DOWN, irregular,
               sizeof(irregular) / sizeof(irregular[0]), 0);
    check_beat("beat L1, irregular frames", BUTTON_L1, 0, 0, RADIO_INPUT_L1, irregular,
               sizeof(irregular) / sizeof(irregular[0]), 0);
    check_beat("beat R1, irregular frames", BUTTON_R1, 0, 0, RADIO_INPUT_R1, irregular + 5,
               sizeof(irregular) / sizeof(irregular[0]) - 5, 0);

    {
        /* (3) One long frame (1013 ms) in a steady 16 ms run: one repeat for it, then the old beat. */
        unsigned with_stall[40];
        for(unsigned i = 0; i < 40; ++i) with_stall[i] = i == 37 ? 0 : 16;
        check_beat("long frame, stick", 0, 127, 0, RADIO_INPUT_RIGHT, with_stall, 40, 1013);
        check_beat("long frame, D-pad", BUTTON_DOWN, 0, 0, RADIO_INPUT_DOWN, with_stall, 40, 1013);
        check_beat("long frame, L1", BUTTON_L1, 0, 0, RADIO_INPUT_L1, with_stall, 40, 1013);
    }

    check_diagonal();
    check_repush("re-push stick", 0, 127, RADIO_INPUT_RIGHT);
    check_repush("re-push D-pad", BUTTON_DOWN, 0, RADIO_INPUT_DOWN);
    check_repush("re-push L1", BUTTON_L1, 0, RADIO_INPUT_L1);
    check_player_two();

    radio_input_shutdown();
    if(failures != 0) {
        printf("radio input check: %u failure%s\n", failures, failures == 1 ? "" : "s");
        return 1;
    }
    printf("radio input check passed\n");
    return 0;
}
