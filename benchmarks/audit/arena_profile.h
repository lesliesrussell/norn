#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <signal.h>
#include <sys/time.h>

enum { RETAIN, RELEASE, BOX, ALLOCATE, FREE, KINDS };
#ifdef NORN_PROFILE_TIMING
static volatile sig_atomic_t profile_active;
static volatile sig_atomic_t profile_ticks[KINDS + 1];
typedef struct { sig_atomic_t previous; } ProfileGuard;
void nr_profile_site(unsigned site) { (void)site; }
void nr_profile_inline(unsigned kind) { (void)kind; }
static ProfileGuard profile_begin(unsigned kind) {
    ProfileGuard guard = {profile_active};
    profile_active |= (sig_atomic_t)(1u << kind);
    return guard;
}
static void profile_end(ProfileGuard *guard) { profile_active = guard->previous; }
static void profile_tick(int signal_number) {
    (void)signal_number;
    sig_atomic_t active = profile_active;
    if (active & (1 << FREE)) ++profile_ticks[FREE];
    else if (active & (1 << ALLOCATE)) ++profile_ticks[ALLOCATE];
    else if (active & (1 << BOX)) ++profile_ticks[BOX];
    else if (active & (1 << RELEASE)) ++profile_ticks[RELEASE];
    else if (active & (1 << RETAIN)) ++profile_ticks[RETAIN];
    else ++profile_ticks[KINDS];
}
static void profile_start(void) {
    struct sigaction action = {0};
    action.sa_handler = profile_tick;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    struct itimerval timer = {{0, 1000}, {0, 1000}};
    if (sigaction(SIGPROF, &action, NULL) || setitimer(ITIMER_PROF, &timer, NULL))
        abort();
}
#define PROFILE(k) ProfileGuard profile_guard __attribute__((cleanup(profile_end))) = profile_begin(k)
#define PROFILE_BOX(t) PROFILE(BOX)
static void profile_report(void) {
    const struct itimerval stop = {0};
    setitimer(ITIMER_PROF, &stop, NULL);
    for (unsigned k = 0; k <= KINDS; ++k)
        fprintf(stderr, "TICKS %u %i\n", k, (int)profile_ticks[k]);
}
#else
static void profile_start(void) {}
static uint64_t profile_counts[KINDS][@SITES@];
static uint64_t profile_box_types[32], profile_box_allocations[32];
static unsigned profile_site, profile_depth[KINDS], profile_box_type = 31;
void nr_profile_site(unsigned site) { profile_site = site; }

typedef struct { unsigned kind, active, old_box; } ProfileGuard;
static ProfileGuard profile_begin(unsigned kind) {
    ProfileGuard guard = {kind, !profile_depth[kind]++, profile_box_type};
    if (guard.active) ++profile_counts[kind][profile_site];
    if (kind == ALLOCATE && profile_box_type < 31) ++profile_box_allocations[profile_box_type];
    return guard;
}
static void profile_end(ProfileGuard *guard) {
    --profile_depth[guard->kind];
    profile_box_type = guard->old_box;
}
void nr_profile_inline(unsigned kind) {
    ProfileGuard guard = profile_begin(kind);
    profile_end(&guard);
}
#define PROFILE(k) ProfileGuard profile_guard __attribute__((cleanup(profile_end))) = profile_begin(k)
#define PROFILE_BOX(t) PROFILE(BOX); profile_box_type = (t); if (profile_guard.active) ++profile_box_types[t]
static void profile_report(void) {
    for (unsigned k = 0; k < KINDS; ++k) {
        for (unsigned j = 0; j < @SITES@; ++j)
            if (profile_counts[k][j])
                fprintf(stderr, "COUNT %u %u %llu\n", k, j, (unsigned long long)profile_counts[k][j]);
    }
    for (unsigned j = 0; j < 32; ++j)
        if (profile_box_types[j] || profile_box_allocations[j])
            fprintf(stderr,"BOX %u %llu %llu\n", j, (unsigned long long)profile_box_types[j],
                    (unsigned long long)profile_box_allocations[j]);
}

#endif
