/* Dev-only GSP transport diagnostics. Observe the existing shared mapping;
 * never consume interrupts or alter queue headers. */
#include <3ds.h>
#include <stdio.h>

static Handle shared_handle;
static unsigned client_id;
static volatile u8 *shared;
static volatile unsigned submit_seq, submit_failures;
typedef struct {
    u32 seq, type, address, size, phase;
    Result result;
} Submit;
static volatile Submit submits[64];

Result __real_svcSendSyncRequest(Handle session);
Result __wrap_svcSendSyncRequest(Handle session)
{
    if (shared || session != *gspGetSessionHandle())
        return __real_svcSendSyncRequest(session);
    u32 *cmd = getThreadCommandBuffer();
    const bool registration = cmd[0] == 0x00130042;
    Result result = __real_svcSendSyncRequest(session);
    if (registration && R_SUCCEEDED(result) && R_SUCCEEDED((Result)cmd[1])) {
        client_id = cmd[2] & 0xff;
        shared_handle = cmd[4];
    }
    return result;
}

Result __real_svcMapMemoryBlock(Handle handle, u32 address, MemPerm my_perm, MemPerm other_perm);
Result __wrap_svcMapMemoryBlock(Handle handle, u32 address, MemPerm my_perm, MemPerm other_perm)
{
    Result result = __real_svcMapMemoryBlock(handle, address, my_perm, other_perm);
    if (shared_handle && handle == shared_handle && R_SUCCEEDED(result) && client_id < 4)
        shared = (volatile u8 *)address;
    return result;
}

Result __real_gspSubmitGxCommand(const u32 command[8]);
Result __wrap_gspSubmitGxCommand(const u32 command[8])
{
    const unsigned seq = __sync_fetch_and_add(&submit_seq, 1);
    volatile Submit *s = &submits[seq & 63];
    s->phase = 0;
    s->seq = seq;
    s->type = command[0];
    s->address = command[1];
    s->size = command[2];
    s->phase = 1;
    Result result = __real_gspSubmitGxCommand(command);
    s->result = result;
    s->phase = 2;
    if (R_FAILED(result))
        __sync_fetch_and_add(&submit_failures, 1);
    return result;
}

bool ctr64_gsp_diag_ready(void) { return shared != NULL; }

void ctr64_gsp_debug(FILE *f, const char *dir)
{
    fprintf(f, "GSP transport: mapped %d client %u submissions %u failures %u\n",
            shared != NULL, client_id, submit_seq, submit_failures);
    if (shared) {
        const volatile u32 *cmd = (const volatile u32 *)(shared + 0x800 + client_id * 0x200);
        const volatile u32 *irq = (const volatile u32 *)(shared + client_id * 0x40);
        fprintf(f, "GSP shared: command header %08lx result %08lx irq header %08lx\n",
                cmd[0], cmd[1], irq[0]);
        if (dir) {
            char path[160];
            snprintf(path, sizeof(path), "%s/gsp_shared.bin", dir);
            FILE *dump = fopen(path, "wb");
            if (dump) {
                fwrite((const void *)shared, 1, 0x1000, dump);
                fclose(dump);
            }
        }
    }
    const unsigned end = submit_seq, start = end > 64 ? end - 64 : 0;
    for (unsigned i = start; i < end; i++) {
        const volatile Submit *s = &submits[i & 63];
        fprintf(f, "  GSP submit %lu type %08lx addr %08lx size %08lx phase %lu result %08lx\n",
                s->seq, s->type, s->address, s->size, s->phase, (u32)s->result);
    }
}
