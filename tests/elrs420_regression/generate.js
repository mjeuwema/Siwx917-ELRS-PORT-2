const fs = require("fs");
function read(p) { return fs.readFileSync(p, "utf8").replace(/\r\n/g, "\n"); }
function between(s, a, b) {
  const i = s.indexOf(a), j = s.indexOf(b, i);
  if (i < 0 || j < 0) throw new Error(a);
  return s.slice(i, j);
}
const port = "../../src/" + (process.argv[2] || "elrs_cpp_lr2021");
const ota = read(port + "/lib/OTA/OTA.cpp");
const fhss = read(port + "/lib/FHSS/FHSS.cpp");
const header = read(port + "/lib/FHSS/FHSS.h");
const main = read(port + "/elrs_main.cpp");
fs.writeFileSync("port_extract.h", [
  between(header, "#define FHSS_SEQUENCE_LEN", "extern volatile uint8_t FHSSptr"),
  read(port + "/lib/FHSS/random.cpp").replace('#include "random.h"', ''),
  between(fhss, "static bool isChannelExcluded", "void FHSSrandomiseFHSSsequence("),
  between(fhss, "uint16_t FHSSrandomiseFHSSsequenceBuild(", "/**\n * @brief Add frequency"),
  between(ota, "static bool OtaChannelDataComplete;", "#if defined(DEBUG_RCVR_LINKSTATS)"),
  between(ota, "void OtaResetChannelDataComplete()", "#endif\n\nstatic bool") + "\n",
  between(ota, "bool ICACHE_RAM_ATTR UnpackChannelData8ch(", "void OtaResetChannelDataComplete()"),
  between(main, "static void resetElrsChannelAcquisition()", "static void forwardCompleteElrsChannels()")
].join("\n"));
