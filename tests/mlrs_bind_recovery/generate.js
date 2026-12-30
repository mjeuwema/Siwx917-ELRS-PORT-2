const fs = require("fs");
const src = fs.readFileSync("../../src/mlrs_ota/mlrs_ota.cpp", "utf8").replace(/\r\n/g, "\n");
function between(start, end) {
  const i = src.indexOf(start);
  const j = src.indexOf(end, i);
  if (i < 0 || j < 0) throw new Error(start);
  return src.slice(i, j);
}
fs.writeFileSync("bind_extract.h", [
  between("static mlrs_bind_exchange g_bind_exchange", "static uint32_t g_bind_storage_retry_ms = 0;") +
    "static uint32_t g_bind_storage_retry_ms = 0;\n",
  between("static bool bind_has_provisioned_key()", "#if MLRS_OTA_IS_TX\nstatic uint16_t clip_rc"),
  between('extern "C" bool mlrs_ota_bind_change_pending(void) {', 'extern "C" void mlrs_ota_loop(void) {')
].join("\n"));
