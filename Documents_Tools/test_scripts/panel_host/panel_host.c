/* PC harness: runs the real control_panel.c and tcp_server.c of the firmware on PC sockets.
 *
 * Build and run: see panel_host.sh. It listens on 127.0.0.1, port CONTROL_PANEL_PORT.
 * One command in each line of stdin acts as the rest of the firmware:
 *   state N    set MACHINE_STATE          owner N    another interface takes the control
 *   warn N     set WARNINGS               get        print "state owner warnings"
 *   reg N HEX  set register N             par N HEX  set parameter N
 *   adc 0|1, ana 0|1, cal 0|1   ADC readings arrive, the ANA board is ready, an ADC calibration runs
 *   cause HEX  the cause of these interlocks is there: the Supervisor sets them again
 *   dead 0|1   the Machine task does not act on its messages
 *   set K NAME make set K (0 to 7) a copy of the live parameters, "-" = no name     noset K   make it empty
 *   store 0|1|2|3  the parameter store works, is offline, fails, or finds a damaged newest copy
 *   refuse 0|1 the value check refuses each write of the panel
 *   alarm T HEX  set interlocks (T = 1) or warnings (T = 2) with the real event_history.c
 *   clock 0|1  the clock of the board is set     flash 0|1  the flash of the history works
 * It also runs the real machine.c, with a simulated Supervisor (10 ms poll).
 * A small datastream server listens on the port + 1 (one client, 8-byte packets), for panel_test.py.
 * It is not a proof for the board: tasks, stacks and the IP stack are different. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <arpa/inet.h>
#include <linux/sockios.h>
#include <netinet/tcp.h>
#define socklen_t socklen_t
#define _SOCKLEN_T_DECLARED
#include "FreeRTOS.h"
#include "apptypes.h"
#include "application_config.h"
#include "rtc_time.h"
#include "machine.h"
#include "ana18b.h"
#include "fw_update.h"
#include "task_message.h"
#include "ps.h"
#include "control_panel.h"
#include "flash_store.h"
#include "event_history.h"
#include "mx25l.h"

struct host_socket { int fd; TickType_t timeout; int txsize; };
__typeof__(SYS_REGS) SYS_REGS; __typeof__(REGS) REGS; __typeof__(PARS) PARS;
static bool m_adc = true;
bool ADC_readings_ok(void) { return m_adc; }
static bool m_ana = true, m_cal; static uint32_t m_cause;
bool ana18b_ready(void) { return m_ana || !(PARS.byName.INTERLOCKS_MASK & ANA_BOARD_INTERLOCK_BIT); }
bool ana18b_is_working(void) { return m_cal; }
ps_state_t get_ps_state(void)   /* as ps.c: the state, and the bits that give the reason */
{
    const float l = PARS.byName.DC_LINK_LOW_INTERLOCK_VAL;
    const bool low = (PARS.byName.INTERLOCKS_MASK & DC_LINK_LOW_INTERLOCK_BIT) && (l > 0.0f) && (REGS.byName.V_DC_LINK < l);
    const bool on = (REGS.byName.MACHINE_STATE == machine_state_ON) && !REGS.byName.INTERLOCKS;
    REGS.byName.PS_STATUS = (on ? PS_STATUS_LOOP_ON_BIT : 0u) | (m_adc ? PS_STATUS_MEAS_VALID_BIT : 0u) | (low ? PS_STATUS_DC_LINK_LOW_BIT : 0u);
    return on ? ps_state_RUNNING : (m_adc && !low) ? ps_state_READY : ps_state_NOT_READY;
}
static int m_port; static ds_control_interface_t m_type;

/* The history of the interlocks and warnings: the real event_history.c on a simulated flash. */
static pthread_mutex_t m_critical = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
void taskENTER_CRITICAL(void) { pthread_mutex_lock(&m_critical); }
void taskEXIT_CRITICAL(void) { pthread_mutex_unlock(&m_critical); }
bool m_no_clock; static volatile bool m_flash_bad; TaskHandle_t xCreatedFlashStoreTask;
static uint8_t m_chip[HISTORY_QSPI_SECTORS * MX25L_SECTOR_SIZE];
mx25l_result_t mx25l_status(void) { return MX25L_OK; }
mx25l_result_t mx25l_read(uint32_t a, void *d, uint32_t n) { memcpy(d, &m_chip[a - HISTORY_QSPI_BASE], n); return m_flash_bad ? MX25L_ERR_TIMEOUT : MX25L_OK; }
mx25l_result_t mx25l_program(uint32_t a, const void *s, uint32_t n) { memcpy(&m_chip[a - HISTORY_QSPI_BASE], s, n); return m_flash_bad ? MX25L_ERR_TIMEOUT : MX25L_OK; }
mx25l_result_t mx25l_erase_sector(uint32_t a) { memset(&m_chip[a - HISTORY_QSPI_BASE], 0xFF, MX25L_SECTOR_SIZE); return MX25L_OK; }
fw_store_result_t flash_store_history_read(uint32_t seq, event_t *e) { return event_history_flash_read(seq, e) ? fw_store_OK : fw_store_EMPTY; }
const char *ps_state_name(uint32_t state) { return (state == ps_state_RUNNING) ? "RUNNING" : "READY"; }

TickType_t xTaskGetTickCount(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (TickType_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
void vTaskDelay(TickType_t t) { usleep(t * 1000); }

/* Tasks as threads, and a simple queue for each task (as task_message.c, but with no urgent places). */
struct task { pthread_t thread; TaskFunction_t f; };
static struct { task_message_t message[16]; unsigned in, out; } m_queue[task_id_COUNT];
static uint32_t m_urgent[task_id_COUNT];
static pthread_mutex_t m_lock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t m_cond = PTHREAD_COND_INITIALIZER;
static volatile bool m_dead;
static void *run(void *p) { ((struct task *)p)->f(NULL); return NULL; }
BaseType_t xTaskCreate(TaskFunction_t f, const char *n, int s, void *p, int prio, TaskHandle_t *h)
{
    struct task *t = calloc(1, sizeof(*t));
    (void)n; (void)s; (void)p; (void)prio;
    t->f = f; *h = t; pthread_create(&t->thread, NULL, run, t); return pdPASS;
}
void task_queue_create(task_id_t task) { (void)task; }
static bool put(task_id_t to, uint32_t type, uint32_t value, bool urgent)
{
    pthread_mutex_lock(&m_lock);
    m_urgent[to] += urgent;
    const bool place = (m_queue[to].in - m_queue[to].out) < 16u;
    if (place) m_queue[to].message[m_queue[to].in++ % 16u] = (task_message_t){ .type = type, .value = value, .urgent = m_urgent[to] };
    pthread_cond_broadcast(&m_cond); pthread_mutex_unlock(&m_lock);
    return place;
}
bool task_send(task_id_t to, uint32_t type, uint32_t value) { return put(to, type, value, false); }
bool task_send_urgent(task_id_t to, uint32_t type, uint32_t value) { return put(to, type, value, true); }
bool task_send_once(task_id_t to, uint32_t type) { return put(to, type, 0u, false); }
bool task_message_is_old(task_id_t self, const task_message_t *m) { return m->urgent != m_urgent[self]; }
/* ticks 0: do not wait. A dead Machine reads its messages and does nothing. */
bool task_receive(task_id_t self, task_message_t *m, uint32_t ticks)
{
    bool got;
    pthread_mutex_lock(&m_lock);
    do
    {
        while ((m_queue[self].in == m_queue[self].out) && (ticks != 0u)) pthread_cond_wait(&m_cond, &m_lock);
        got = m_queue[self].in != m_queue[self].out;
        if (got) *m = m_queue[self].message[m_queue[self].out++ % 16u];
    } while (got && m_dead && (self == task_id_MACHINE));
    pthread_mutex_unlock(&m_lock);
    return got;
}

/* The answer of the Machine: the number of the thread is its handle. */
static struct { uint32_t value; bool there; } m_answer[64]; static uint32_t m_threads; static __thread uint32_t m_self;
TaskHandle_t xTaskGetCurrentTaskHandle(void) { if (m_self == 0u) m_self = __atomic_add_fetch(&m_threads, 1u, __ATOMIC_SEQ_CST); if (m_self > 63u) abort(); return (TaskHandle_t)(uintptr_t)m_self; }
BaseType_t xTaskNotifyStateClearIndexed(TaskHandle_t t, UBaseType_t i) { (void)t; (void)i; pthread_mutex_lock(&m_lock); m_answer[m_self].there = false; pthread_mutex_unlock(&m_lock); return pdTRUE; }
BaseType_t xTaskNotifyIndexed(TaskHandle_t t, UBaseType_t i, uint32_t value, int action)
{ (void)i; (void)action; pthread_mutex_lock(&m_lock); m_answer[(uintptr_t)t].value = value; m_answer[(uintptr_t)t].there = true; pthread_cond_broadcast(&m_cond); pthread_mutex_unlock(&m_lock); return pdPASS; }
BaseType_t xTaskNotifyWaitIndexed(UBaseType_t i, uint32_t c1, uint32_t c2, uint32_t *value, TickType_t t)
{
    struct timespec end; (void)i; (void)c1; (void)c2;
    clock_gettime(CLOCK_REALTIME, &end); end.tv_nsec += (long)(t % 1000u) * 1000000; end.tv_sec += t / 1000u + end.tv_nsec / 1000000000; end.tv_nsec %= 1000000000;
    pthread_mutex_lock(&m_lock);
    while (!m_answer[m_self].there && (pthread_cond_timedwait(&m_cond, &m_lock, &end) == 0)) { }
    const bool got = m_answer[m_self].there; *value = m_answer[m_self].value; m_answer[m_self].there = false;
    pthread_mutex_unlock(&m_lock); return got ? pdTRUE : pdFALSE;
}

static Socket_t wrap(int fd, int tx) { Socket_t s = calloc(1, sizeof(*s)); s->fd = fd; s->timeout = 5000; s->txsize = tx; return s; }
Socket_t FreeRTOS_socket(int a, int b, int c) { (void)a; (void)b; (void)c; int one = 1, fd = socket(AF_INET, SOCK_STREAM, 0); setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, 4); return wrap(fd, 4096); }
BaseType_t FreeRTOS_bind(Socket_t s, struct freertos_sockaddr *a, socklen_t n)
{ (void)n; struct sockaddr_in x = { .sin_family = AF_INET, .sin_port = htons(m_port ? m_port : a->sin_port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) }; return bind(s->fd, (void *)&x, sizeof(x)); }
BaseType_t FreeRTOS_listen(Socket_t s, BaseType_t n) { return listen(s->fd, (int)n); }
static bool ready(int fd, TickType_t t) { struct pollfd p = { fd, POLLIN, 0 }; return poll(&p, 1, t == portMAX_DELAY ? -1 : (int)t) > 0; }
Socket_t FreeRTOS_accept(Socket_t s, struct freertos_sockaddr *a, socklen_t *n)
{
    struct sockaddr_in x; socklen_t l = sizeof(x); (void)n;
    if (!ready(s->fd, s->timeout)) return NULL;
    int fd = accept(s->fd, (void *)&x, &l), one = 1;
    if (fd < 0) return NULL;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, 4);
    a->sin_address.ulIP_IPv4 = x.sin_addr.s_addr;
    return wrap(fd, s->txsize);
}
BaseType_t FreeRTOS_setsockopt(Socket_t s, int l, int o, const void *v, size_t n)
{ (void)l; (void)n; if (o == FREERTOS_SO_RCVTIMEO) s->timeout = *(const TickType_t *)v; else s->txsize = ((const WinProperties_t *)v)->lTxBufSize; return 0; }
BaseType_t FreeRTOS_recv(Socket_t s, void *p, size_t n, int f)
{
    char drop[1500];
    if (!ready(s->fd, (f & FREERTOS_MSG_DONTWAIT) ? 0 : s->timeout)) return 0;
    ssize_t r = recv(s->fd, p ? p : drop, p ? n : sizeof(drop), 0);
    return (r <= 0) ? -1 : r;
}
BaseType_t FreeRTOS_tx_size(ConstSocket_t s) { int q = 0; ioctl(s->fd, SIOCOUTQ, &q); return q; }
BaseType_t FreeRTOS_tx_space(ConstSocket_t s) { BaseType_t v = s->txsize - FreeRTOS_tx_size(s); return v < 0 ? 0 : v; }
BaseType_t FreeRTOS_send(Socket_t s, const void *p, size_t n, int f)
{
    if ((BaseType_t)n > FreeRTOS_tx_space(s)) { fprintf(stderr, "HARNESS: send %zu with no space\n", n); }
    return send(s->fd, p, n, MSG_NOSIGNAL | ((f & FREERTOS_MSG_DONTWAIT) ? MSG_DONTWAIT : 0));
}
BaseType_t FreeRTOS_shutdown(Socket_t s, int h) { (void)h; return shutdown(s->fd, SHUT_WR); }
BaseType_t FreeRTOS_closesocket(Socket_t s) { close(s->fd); free(s); return 0; }
BaseType_t FreeRTOS_issocketconnected(Socket_t s) { char c; ssize_t r = recv(s->fd, &c, 1, MSG_PEEK | MSG_DONTWAIT); return (r > 0) || ((r < 0) && (errno == EAGAIN)); }
BaseType_t xSocketValid(ConstSocket_t s) { return (s != NULL) && (s != FREERTOS_INVALID_SOCKET); }
uint32_t FreeRTOS_GetIPAddress(void) { return htonl(INADDR_LOOPBACK); }
const char *FreeRTOS_inet_ntoa(uint32_t ip, char *b) { struct in_addr a = { ip }; return strcpy(b, inet_ntoa(a)); }


/* The Supervisor: interlocks, its Reset, and the state of the loop. */
TaskHandle_t xCreatedSupervisorTask; static struct task m_supervisor;
supervisor_state_t get_supervisor_state(void) { return (supervisor_state_t)REGS.byName.SUPERVISOR_STATE; }
static void setInterlock(uint32_t bit)
{
    if (!(bit & PARS.byName.INTERLOCKS_MASK)) return;
    setAlarm(event_INTERLOCK, bit); REGS.byName.SUPERVISOR_STATE = supervisor_state_INTERLOCK;
    if (REGS.byName.MACHINE_STATE != machine_state_INTERLOCK) (void)task_send_urgent(task_id_MACHINE, machine_message_SUPERVISOR_INTERLOCK_SET, bit);
}
static void *supervisor(void *p)
{
    (void)p;
    for (;;)
    {
        task_message_t m;
        usleep(10000);
        while (task_receive(task_id_PS, &m, 0u)) { }
        const bool full = task_receive(task_id_SUPERVISOR, &m, 0u);
        if (full && (m.type == supervisor_message_SET_SOFT_INTERLOCK)) setInterlock(SOFT_INTERLOCK_BIT);
        if (full && (m.type == supervisor_message_RESET))
        {
            clearAlarms(REGS.byName.SUPERVISOR_STATE == supervisor_state_INTERLOCK);
            if (REGS.byName.SUPERVISOR_STATE == supervisor_state_INTERLOCK)
            { usleep(50000); REGS.byName.SUPERVISOR_STATE = supervisor_state_OK; }
            for (uint32_t b = 1; b; b <<= 1) if (m_cause & b) setInterlock(b);
            if (REGS.byName.SUPERVISOR_STATE == supervisor_state_OK) (void)task_send(task_id_MACHINE, machine_message_SUPERVISOR_RESET_DONE, 0u);
        }
        for (uint32_t b = 1; b; b <<= 1) if (m_cause & b) setInterlock(b);
        (void)get_ps_state();   /* PS_STATUS: the loop runs or not */
    }
    return NULL;
}
/* The parameter store, as flash_store.c: the task gives the result 0.2 s after the command. */
static ds_parameters_t m_set[FLASH_STORE_SET_COUNT]; static char m_name[FLASH_STORE_SET_COUNT][FLASH_STORE_NAME_BYTES];
static unsigned m_store; static bool m_refuse; static volatile uint32_t m_request; static uint32_t m_request_set; static ds_parameters_t m_snapshot;
void flash_store_set_name(uint32_t set, char name[FLASH_STORE_NAME_BYTES]) { memcpy(name, m_name[set], FLASH_STORE_NAME_BYTES); }
static void *store(void *p)
{
    (void)p;
    event_history_flash_start();
    for (;; usleep(5000))
    {
        const uint32_t k = m_request_set; flash_store_status_t r;
        event_history_flash_save();
        if (!m_request) continue;
        usleep(200000);
        const bool valid = REGS.byName.PARAMS_SETS_VALID >> k & 1;
        if (m_store == 2) r = flash_store_status_FAILED;
        else if (m_request == command_SAVE_PARAMETERS)
        {
            r = (valid && !memcmp(&m_set[k], &m_snapshot, sizeof(m_snapshot))) ? flash_store_status_UNCHANGED : flash_store_status_SAVED;
            m_set[k] = m_snapshot; REGS.byName.PARAMS_SETS_VALID |= 1u << k;
        }
        else if (!valid) r = flash_store_status_REFUSED;
        else
        {
            PARS = m_set[k]; REGS.byName.V_PS_SETPOINT = PARS.byName.V_PS_SETPOINT; REGS.byName.PARAMS_SET_ACTIVE = k;
            r = (m_store == 3) ? flash_store_status_RESTORED : flash_store_status_LOADED;
        }
        m_request = 0; REGS.byName.PARAMS_STORE_STATUS = r;
    }
    return NULL;
}
static refusal_t store_request(uint32_t command)
{
    const refusal_t why = (m_store == 1) ? refusal_STORE_OFFLINE : m_request ? refusal_STORE_BUSY : refusal_NONE;
    if (why != refusal_NONE) { if (!m_request) REGS.byName.PARAMS_STORE_STATUS = (m_store == 1) ? flash_store_status_OFFLINE : flash_store_status_REFUSED; return why; }
    m_request_set = REGS.byName.PARAMS_SET; m_snapshot = PARS; REGS.byName.PARAMS_STORE_STATUS = flash_store_status_BUSY; m_request = command; return why;
}
/* The parts of the tasks in m_rules[]. */
bool flash_store_is_loading(void) { return m_request == command_LOAD_PARAMETERS; }
refusal_t flash_store_start_load(void) { return store_request(command_LOAD_PARAMETERS); }
void flash_store_load_refused(refusal_t why) { (void)why; if (!m_request) REGS.byName.PARAMS_STORE_STATUS = (m_store == 1) ? flash_store_status_OFFLINE : flash_store_status_REFUSED; }
refusal_t ana18b_start_work(ana18b_message_t m) { (void)m; return refusal_NONE; }
refusal_t fw_update_start(fw_update_message_t m) { (void)m; return refusal_NO_IMAGE; }
void fw_update_install_refused(refusal_t why) { (void)why; }
void fw_update_rollback_refused(refusal_t why) { (void)why; }
bool fw_update_is_working(void) { return false; }
/* As dsProcessSysCommand() and dsProcessUserSysCommand(), for the state commands. */
static refusal_t sys_command(uint32_t command)
{
    switch (command)
    {
        case command_OFF:       return machine_command(machine_message_GO_TO_OFF);
        case command_STANDBY:   return machine_command(machine_message_GO_TO_STANDBY);
        case command_ON:        return machine_command(machine_message_GO_TO_ON);
        case command_RESET:     return machine_command(machine_message_RESET);
        case command_INTERLOCK: return machine_command(machine_message_SET_SOFT_INTERLOCK);
        case command_LOAD_PARAMETERS: return machine_command(machine_message_LOAD_PARAMETERS);
        case command_SAVE_PARAMETERS: return store_request(command);
        default:                return refusal_NOT_AVAILABLE;
    }
}
bool dsProcessSysCommand(ds_sys_command_t c, uint32_t in, uint32_t *out, reply_t *reply)
{ (void)in; *out = sys_command(c); reply->val = *out ? -1 : 0; fprintf(stderr, "panel command %u: %s\n", c, *out ? "refused" : "OK"); return true; }
void dsSetRegister(uint16_t address, uint32_t value, reply_t *reply)
{
    float f; memcpy(&f, &value, sizeof(f)); fprintf(stderr, "panel write register %u: %.6f\n", address, (double)f);
    if (m_refuse) { reply->val = -5; return; }
    REGS.byAddress[address] = value; reply->val = WRITE_REGISTER_OK_REPLY_VAL;
}
void dsSetParameter(uint16_t address, uint32_t value, reply_t *reply)
{
    float f; memcpy(&f, &value, sizeof(f)); fprintf(stderr, "panel write parameter %u: %.6f\n", address, (double)f);
    if (m_refuse) { reply->val = -5; return; }
    PARS.byAddress[address] = value; reply->val = WRITE_PARAMETER_OK_REPLY_VAL;
}
bool dsProcessControlInterfaceCommand(void) { SYS_REGS.byName.CONTROL_INTERFACE = m_type; return true; }
bool dsReleaseOwnControl(void)
{
    if (SYS_REGS.byName.CONTROL_INTERFACE != m_type) return false;
    SYS_REGS.byName.CONTROL_INTERFACE = ds_control_UNDECIDED; return true;
}
bool dsControlClientLost(void)      /* with the callback of the firmware */
{
    if (!dsReleaseOwnControl()) return false;
    if (get_machine_state() == machine_state_ON) setAlarm(event_WARNING, CONTROL_LOST_WARNING_BIT);
    return true;
}
bool dsRegisterControlTask(TaskHandle_t h, ds_control_interface_t t, const char *n) { (void)h; (void)n; m_type = t; return true; }
BaseType_t print_debug(char *s) { fprintf(stderr, "debug: %s", s); return pdPASS; }
uint32_t rtc_time_now_s(void) { return (uint32_t)time(NULL); }
void rtc_time_split(uint32_t u, rtc_time_parts_t *p)
{ time_t t = u; struct tm g; gmtime_r(&t, &g); *p = (rtc_time_parts_t){ (uint16_t)(g.tm_year + 1900), (uint8_t)(g.tm_mon + 1), (uint8_t)g.tm_mday, (uint8_t)g.tm_hour, (uint8_t)g.tm_min, (uint8_t)g.tm_sec }; }

int rtc_time_format_iso(char *out, size_t max, uint32_t u)
{ rtc_time_parts_t p; rtc_time_split(u, &p); return snprintf(out, max, "%04u-%02u-%02uT%02u:%02u:%02uZ", p.year, p.month, p.day, p.hour, p.minute, p.second); }

/* Packets of 8 bytes: type or status, address, value. Only the types that panel_test.py uses. */
static void *datastream(void *p)
{
    struct { int16_t type; uint16_t address; uint32_t value; } m;
    struct sockaddr_in x = { .sin_family = AF_INET, .sin_port = htons((uint16_t)(m_port + 1)), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    int one = 1, s = socket(AF_INET, SOCK_STREAM, 0); (void)p;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, 4);
    if (bind(s, (void *)&x, sizeof(x)) || listen(s, 1)) { perror("datastream"); return NULL; }
    for (;;)
    {
        int c = accept(s, NULL, NULL);
        while (recv(c, &m, sizeof(m), MSG_WAITALL) == (ssize_t)sizeof(m))
        {
            const bool owner = SYS_REGS.byName.CONTROL_INTERFACE == ds_control_TCP_DATASTREAM;
            int16_t ok = 1;
            /* As the board: an address outside the map is refused (check_map() of panel_test.py uses it). */
            if ((((m.type == 1) || (m.type == 2)) && (m.address >= sizeof(REGS) / 4u)) ||
                (((m.type == 3) || (m.type == 4)) && (m.address >= sizeof(PARS) / 4u))) { m.type = -1; }
            switch (m.type)
            {
                case 0: ok = (owner && sys_command(m.address)) ? 0 : -1; break;
                case 1: REGS.byName.RTC_TIME = (uint32_t)time(NULL); m.value = REGS.byAddress[m.address]; break;
                case 2: if (owner) REGS.byAddress[m.address] = m.value; else ok = -1; break;
                case 3: m.value = PARS.byAddress[m.address]; break;
                case 4: if (owner) PARS.byAddress[m.address] = m.value; else ok = -1; break;
                case 5: SYS_REGS.byName.CONTROL_INTERFACE = m.value ? ds_control_TCP_DATASTREAM : ds_control_UNDECIDED; break;
                case 6: if (m.address == 2) m.value = SYS_REGS.byName.CONTROL_INTERFACE; else ok = -1; break;
                default: ok = -1; break;
            }
            m.type = ok;
            send(c, &m, sizeof(m), MSG_NOSIGNAL);
        }
        close(c);
    }
}

/* An argument is the port, so that some harnesses can run at the same time. */
int main(int argc, char **argv)
{
    char line[80], name[40]; unsigned v, w; pthread_t ds, st;
    m_port = (argc > 1) ? atoi(argv[1]) : 0;
    if (m_port) pthread_create(&ds, NULL, datastream, NULL);
    PARS.byName.INTERLOCKS_MASK = 0xFFFFFFFFu; REGS.byName.SUPERVISOR_STATE = supervisor_state_OK;
    task_app_machine_create(); xCreatedSupervisorTask = &m_supervisor; pthread_create(&m_supervisor.thread, NULL, supervisor, NULL);
    event_history_boot();
    pthread_create(&st, NULL, store, NULL);
    task_app_control_panel_create();
    while (fgets(line, sizeof(line), stdin))
    {
        if (sscanf(line, "state %u", &v) == 1) { REGS.byName.MACHINE_STATE = v; REGS.byName.SUPERVISOR_STATE = (v == machine_state_INTERLOCK) ? supervisor_state_INTERLOCK : supervisor_state_OK; }
        if (sscanf(line, "owner %u", &v) == 1) SYS_REGS.byName.CONTROL_INTERFACE = v;
        if (sscanf(line, "warn %u", &v) == 1)  REGS.byName.WARNINGS = v;
        if (sscanf(line, "reg %u %x", &v, &w) == 2) REGS.byAddress[v] = w;
        if (sscanf(line, "par %u %x", &v, &w) == 2) PARS.byAddress[v] = w;
        if (sscanf(line, "adc %u", &v) == 1)   m_adc = v != 0;
        if (sscanf(line, "ana %u", &v) == 1)   m_ana = v != 0;
        if (sscanf(line, "cal %u", &v) == 1)   m_cal = v != 0;
        if (sscanf(line, "dead %u", &v) == 1)  m_dead = v != 0;
        if (sscanf(line, "store %u", &v) == 1) m_store = v;
        if (sscanf(line, "alarm %u %x", &v, &w) == 2) setAlarm((event_type_t)v, w);
        if (sscanf(line, "clock %u", &v) == 1) m_no_clock = v == 0;
        if (sscanf(line, "flash %u", &v) == 1) m_flash_bad = v == 0;
        if (sscanf(line, "refuse %u", &v) == 1) m_refuse = v != 0;
        if (sscanf(line, "noset %u", &v) == 1) REGS.byName.PARAMS_SETS_VALID &= ~(1u << v);
        if (sscanf(line, "set %u %31[^\n]", &v, name) == 2)
        { m_set[v] = PARS; strcpy(m_name[v], strcmp(name, "-") ? name : ""); REGS.byName.PARAMS_SETS_VALID |= 1u << v; }
        if (sscanf(line, "cause %x", &v) == 1) m_cause = v;
        printf("%u %u 0x%X\n", REGS.byName.MACHINE_STATE, SYS_REGS.byName.CONTROL_INTERFACE, REGS.byName.WARNINGS);
        fflush(stdout);
    }
    return 0;
}
