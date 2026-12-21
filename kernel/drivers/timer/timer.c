/* NovaOS — generic tick counter on top of the selected timer backend. */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/lapic.h>
#include <arch/x86_64/pit.h>
#include <nova/cmdline.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/sched.h>
#include <nova/timer.h>

static volatile uint64_t ticks;
static uint32_t freq;
static const char *source = "none";

void timer_tick(void)
{
    ticks++;
    sched_tick();
}

void timer_init(uint32_t hz)
{
    kassert(hz >= 19 && hz <= 10000);
    bool force_pit = cmdline_has("timer", "pit");

    if (!force_pit && lapic_timer_start(hz, &freq)) {
        source = "LAPIC timer";
    } else {
        pit_start_periodic(hz, &freq);
        source = "PIT";
    }
    klog("timer", "source: %s at %u Hz%s", source, freq,
         force_pit ? " (forced by timer=pit)" : "");
}

uint64_t timer_ticks(void) { return ticks; }
uint32_t timer_frequency(void) { return freq; }
const char *timer_source(void) { return source; }

uint64_t timer_uptime_ms(void)
{
    return freq ? ticks * 1000 / freq : 0;
}

void timer_sleep_ms(uint64_t ms)
{
    if (sched_running()) {
        sched_sleep_ms(ms);
        return;
    }
    kassert(cpu_interrupts_enabled());
    uint64_t until = timer_uptime_ms() + ms;
    while (timer_uptime_ms() < until)
        cpu_hlt();
}
