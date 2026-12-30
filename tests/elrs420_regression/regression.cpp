#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#define ICACHE_RAM_ATTR
#define CRSF_CHANNEL_VALUE_UNSET 0xffff
#define CRSF_NUM_CHANNELS 16
enum { smWideOr8ch, smHybridOr16ch, sm12ch };
static uint8_t OtaSwitchModeCurrent, OtaNumChannels;
static uint32_t ChannelData[16];
static uint32_t OtaUplinkPowerDecodeCount;
static uint8_t OtaLastUplinkPowerDecodeSource;
static bool isArmed;
static struct { int uplink_TX_Power; } linkStats;
static int constrain(int v,int lo,int hi) { return std::min(std::max(v,lo),hi); }
static uint32_t BIT_to_CRSF(bool v) { return v ? 1811 : 172; }
struct OTA_Channels_4x10 { uint32_t values[4]; };
struct OTA_Packet8_s {
    struct { bool isArmed, isHighAux, stubbornAck; uint8_t uplinkPower;
             OTA_Channels_4x10 chLow, chHigh; } rc;
};
using OTA_Packet_s = OTA_Packet8_s;
static void UnpackChannels4x10ToUInt11(const OTA_Channels_4x10 *src, uint32_t *dst) {
    memcpy(dst, src->values, sizeof(src->values));
}
#include "port_extract.h"

static void test_channels() {
    OTA_Packet8_s p = {};
    for (uint8_t mode = 0; mode < 3; ++mode) {
        OtaSwitchModeCurrent = mode;
        OtaNumChannels = mode == smHybridOr16ch ? 16 : mode == sm12ch ? 12 : 8;
        resetElrsChannelAcquisition();
        assert(!OtaIsChannelDataComplete(ChannelData));
        p.rc.isHighAux = false;
        UnpackChannelData8ch(&p, ChannelData);
        assert(OtaIsChannelDataComplete(ChannelData) == (mode == smWideOr8ch));
        p.rc.isHighAux = true;
        UnpackChannelData8ch(&p, ChannelData);
        assert(OtaIsChannelDataComplete(ChannelData));
        if (mode == smWideOr8ch) assert(OtaNumChannels == 12);
        resetElrsChannelAcquisition();
        assert(!OtaIsChannelDataComplete(ChannelData));
        if (mode != smWideOr8ch) {
            p.rc.isHighAux = true;
            UnpackChannelData8ch(&p, ChannelData);
            assert(!OtaIsChannelDataComplete(ChannelData));
            p.rc.isHighAux = false;
            UnpackChannelData8ch(&p, ChannelData);
            assert(OtaIsChannelDataComplete(ChannelData));
        }
    }
}
static void test_fhss() {
    const fhss_config_t configs[] = {
        {"FCC915", 903500000, 926900000, 40, 915000000, 0, {}},
        {"FCC915W", 903000000, 926000000, 24, 915000000, 0, {}},
        {"ISM2G4", 2400400000U, 2479400000U, 80, 2440000000U, 0, {}},
        {"BR915", 902700000, 927300000, 42, 921000000, 1, {{8,20}}},
    };
    for (const auto &cfg : configs) {
        const auto count = getUsableChannelCount(&cfg);
        uint8_t a[256] = {}, b[256] = {};
        for (uint32_t seed : {0U, 0x12345678U, 0xffffffffU}) {
            const auto n = FHSSrandomiseFHSSsequenceBuild(seed,&cfg,a);
            assert(n == 256 / count * count);
            assert(FHSSrandomiseFHSSsequenceBuild(seed,&cfg,b) == n);
            assert(memcmp(a,b,n) == 0);
            for (uint16_t start=0; start<n; start+=count) {
                bool seen[256]={};
                assert(a[start] == getSyncChannel(&cfg));
                for (uint16_t i=start; i<start+count; ++i) {
                    assert(a[i] < cfg.freq_count && !isChannelExcluded(a[i],&cfg));
                    assert(!seen[a[i]]);
                    seen[a[i]]=true;
                    auto partner=FHSSgetGeminiChannel(&cfg,a[i]);
                    assert(partner != a[i] && !isChannelExcluded(partner,&cfg));
                }
            }
        }
    }
}
int main() {
    test_channels();
    test_fhss();
    puts("PASS: ELRS 4.2 channel acquisition and FHSS");
}
