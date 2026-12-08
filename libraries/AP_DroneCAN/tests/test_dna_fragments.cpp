// Exploratory test: how the DNA server reacts to a stale follow-up fragment
// from a second node when nodes use different UID fragment sizes.
#include <AP_gtest.h>
#include <AP_HAL/AP_HAL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

const AP_HAL::HAL &hal = AP_HAL::get_HAL();

#if HAL_ENABLE_DRONECAN_DRIVERS
#include <AP_DroneCAN/AP_DroneCAN.h>

namespace
{

class MemoryStorage : public AP_HAL::Storage
{
public:
    void init() override {}
    void read_block(void *dst, uint16_t src, size_t size) override
    {
        memcpy(dst, &bytes[src], size);
    }
    void write_block(uint16_t dst, const void *src, size_t size) override
    {
        memcpy(&bytes[dst], src, size);
    }
private:
    uint8_t bytes[HAL_STORAGE_SIZE];
};

class CaptureInterface : public CanardInterface
{
public:
    CaptureInterface() : CanardInterface(1) {}
    bool broadcast(const Canard::Transfer &transfer) override
    {
        CanardRxTransfer rx{};
        rx.payload_head = static_cast<const uint8_t *>(transfer.payload);
        rx.payload_len = transfer.payload_len;
#if CANARD_ENABLE_TAO_OPTION
        rx.tao = true;
#endif
        replies++;
        return !uavcan_protocol_dynamic_node_id_Allocation_decode(&rx, &reply);
    }
    unsigned replies;
    uavcan_protocol_dynamic_node_id_Allocation reply;
};

MemoryStorage storage;
AP_DroneCAN *dronecan;
CaptureInterface *iface;
AP_DroneCAN_DNA_Server *server;

void setup_server()
{
    if (server != nullptr) {
        return;
    }
    AP_HAL::get_HAL_mutable().storage = &storage;
    dronecan = new AP_DroneCAN(0);
    iface = new CaptureInterface();
    server = new AP_DroneCAN_DNA_Server(*dronecan, *iface, 1);
    uint8_t server_uid[16] = {0xEE};
    ASSERT_TRUE(server->init(server_uid, sizeof(server_uid), 10));
}

// fragment size a node uses when continuing from a given offset
uint8_t frag_len(const std::vector<uint8_t> &pattern, uint8_t offset)
{
    uint8_t boundary = 0;
    for (uint8_t len : pattern) {
        if (boundary == offset) {
            return len;
        }
        boundary += len;
    }
    return (16 - offset) < 6 ? (16 - offset) : 6;
}

std::string pattern_name(const std::vector<uint8_t> &p)
{
    std::string s;
    for (size_t i = 0; i < p.size(); i++) {
        s += (i ? "-" : "") + std::to_string(p[i]);
    }
    return s;
}

std::string hex(const uint8_t *d, uint8_t len)
{
    std::string s;
    char b[4];
    for (uint8_t i = 0; i < len; i++) {
        snprintf(b, sizeof(b), "%02X", d[i]);
        s += b;
        if (i == 5 || i == 11) {
            s += ' ';
        }
    }
    return s;
}

// send one fragment of a UID; returns true if the server replied
bool send(const uint8_t *uid, uint8_t offset, uint8_t len)
{
    CanardRxTransfer transfer{};
    uavcan_protocol_dynamic_node_id_Allocation msg{};
    msg.first_part_of_unique_id = offset == 0;
    msg.unique_id.len = len;
    memcpy(msg.unique_id.data, &uid[offset], len);
    const unsigned before = iface->replies;
    server->handle_allocation(transfer, msg);
    return iface->replies != before;
}

struct Result {
    std::string a, b;
    int stage;
    std::string trace;
    std::string outcome;
    bool fake;
};

std::vector<Result> results;
unsigned scenario_id;

/*
  Node A and node B share the first 6 bytes of their UID.
  1. A sends its first fragment. Both A and B see the echo and match it.
  2. B schedules a follow-up from that echo offset, but it is delayed.
  3. A sends follow-ups (stage count).
  4. B's stale follow-up arrives.
  5. A keeps going while the echo still matches its own UID.
 */
void run_case(const std::vector<uint8_t> &pa, const std::vector<uint8_t> &pb, int stage)
{
    setup_server();
    scenario_id++;
    uint8_t uid_a[16], uid_b[16];
    for (uint8_t i = 0; i < 16; i++) {
        uid_a[i] = 0xA0 + i;
        uid_b[i] = 0xB0 + i;
    }
    // shared prefix, unique per scenario so database entries never repeat
    for (uint8_t i = 0; i < 6; i++) {
        uid_a[i] = uid_b[i] = (i == 0) ? uint8_t(scenario_id) : uint8_t(0x50 + i);
    }

    Result r{pattern_name(pa), pattern_name(pb), stage, "", "", false};
    char line[160];

    // step 1
    uint8_t len = frag_len(pa, 0);
    send(uid_a, 0, len);
    uint8_t echo = iface->reply.unique_id.len;
    snprintf(line, sizeof(line), "A[0+%u] echo=%u; ", len, echo);
    r.trace += line;

    // step 2: B prepares a follow-up from this echo
    const uint8_t b_off = echo;
    const uint8_t b_len = frag_len(pb, b_off);

    // step 3: A continues for `stage` fragments
    for (int i = 0; i < stage && echo < 16; i++) {
        len = frag_len(pa, echo);
        send(uid_a, echo, len);
        snprintf(line, sizeof(line), "A[%u+%u] echo=%u; ", echo, len, iface->reply.unique_id.len);
        r.trace += line;
        echo = iface->reply.unique_id.len;
    }
    if (iface->reply.unique_id.len == 16) {
        r.trace += "(A done before B) ";
        r.outcome = "A allocated before stale B arrived";
        results.push_back(r);
        return;
    }

    // step 4: stale B fragment
    const bool replied = send(uid_b, b_off, b_len);
    snprintf(line, sizeof(line), "staleB[%u+%u] -> %s; ", b_off, b_len,
             replied ? "ACCEPTED" : "ignored");
    r.trace += line;
    if (replied) {
        const uint8_t l = iface->reply.unique_id.len;
        snprintf(line, sizeof(line), "echo=%u ", l);
        r.trace += line;
        if (l == 16) {
            const bool is_a = memcmp(iface->reply.unique_id.data, uid_a, 16) == 0;
            const bool is_b = memcmp(iface->reply.unique_id.data, uid_b, 16) == 0;
            r.fake = !is_a && !is_b;
            snprintf(line, sizeof(line), "ALLOCATED node %u to UID %s; ",
                     iface->reply.node_id, hex(iface->reply.unique_id.data, 16).c_str());
            r.trace += line;
            r.outcome = r.fake ? "FAKE UID stored in database" : "real UID allocated";
            results.push_back(r);
            return;
        }
        echo = l;
    }

    // step 5: A continues only if the echo still matches its own UID
    while (echo < 16) {
        if (memcmp(iface->reply.unique_id.data, uid_a, echo) != 0) {
            r.trace += "echo no longer matches A -> A restarts";
            r.outcome = "partial UID corrupted, A must restart (no DB write)";
            results.push_back(r);
            return;
        }
        len = frag_len(pa, echo);
        if (!send(uid_a, echo, len)) {
            snprintf(line, sizeof(line), "A[%u+%u] ignored -> A times out", echo, len);
            r.trace += line;
            r.outcome = "A stalled, retries after timeout";
            results.push_back(r);
            return;
        }
        snprintf(line, sizeof(line), "A[%u+%u] echo=%u; ", echo, len, iface->reply.unique_id.len);
        r.trace += line;
        echo = iface->reply.unique_id.len;
    }
    const bool ok = memcmp(iface->reply.unique_id.data, uid_a, 16) == 0;
    snprintf(line, sizeof(line), "ALLOCATED node %u", iface->reply.node_id);
    r.trace += line;
    r.fake = !ok;
    r.outcome = ok ? "OK, A allocated, stale B harmless" : "FAKE UID stored in database";
    results.push_back(r);
}

TEST(DroneCAN_DNA_Fragments, Matrix)
{
    const std::vector<std::vector<uint8_t>> patterns {
        {6, 6, 4}, {4, 6, 6}, {6, 4, 6}, {4, 4, 4, 4}, {5, 5, 6},
    };
    for (const auto &pa : patterns) {
        for (const auto &pb : patterns) {
            for (int stage = 1; stage <= 2; stage++) {
                run_case(pa, pb, stage);
            }
        }
    }

    const char *path = getenv("DNA_RESULT_FILE");
    FILE *f = path ? fopen(path, "w") : stdout;
    unsigned fakes = 0;
    fprintf(f, "| A sizes | B sizes | A frags before stale B | Outcome | Server trace |\n");
    fprintf(f, "|---|---|---|---|---|\n");
    for (const auto &r : results) {
        fakes += r.fake;
        fprintf(f, "| %s | %s | %d | %s%s | %s |\n", r.a.c_str(), r.b.c_str(), r.stage,
                r.fake ? "**" : "", (r.outcome + (r.fake ? "**" : "")).c_str(), r.trace.c_str());
    }
    fprintf(f, "\nTotal cases: %u, fake UID allocations: %u\n", unsigned(results.size()), fakes);
    if (f != stdout) {
        fclose(f);
    }
    printf("Total cases: %u, fake UID allocations: %u\n", unsigned(results.size()), fakes);
    // Report only. This test documents behaviour, it does not assert a fix.
}

} // namespace
#endif // HAL_ENABLE_DRONECAN_DRIVERS

AP_GTEST_MAIN()
