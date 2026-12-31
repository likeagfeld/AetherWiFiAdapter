# SPDX-License-Identifier: GPL-3.0-only
"""Adds the measuring pages to a copy of the firmware source. Usage: apply.py <firmware dir>
Every change is one marked place; a place that is not found exactly once stops the build."""
import sys

root = sys.argv[1]


def edit(path, pairs):
    p = root + "/" + path
    s = open(p, encoding="utf-8", newline="").read()
    for old, new in pairs:
        if s.count(old) != 1:
            sys.exit("apply.py: %s: %d places for %r" % (path, s.count(old), old[:60]))
        s = s.replace(old, new)
    open(p, "w", encoding="utf-8", newline="\n").write(s)


edit("main/Kconfig.projbuild", [(
    "config AW_PINSET_P1\n",
    "config AW_MEAS\n    bool \"Measuring image: memory pages and the helper library (never a release)\"\n"
    "    default n\n    depends on AW_NET\n\n"
    "config AW_MEAS_PAGES\n    bool \"The measuring pages, sets and crash record (n: a firmware for players keeps only the platform layer)\"\n"
    "    default y\n    depends on AW_MEAS\n\nconfig AW_PINSET_P1\n")])

edit("main/CMakeLists.txt", [
    ("    set(embed \"web/index.html\")\n",
     "    set(embed \"web/index.html\")\n    if(CONFIG_AW_MEAS)\n"
     "        list(APPEND srcs \"net/aw_meas.c\")\n    endif()\n"),
    # not under a setting: the settings are not known yet when the build reads what a component needs
    ("idf_component_register(\n", "set(more aw_helper esp_http_client esp-tls mbedtls heap esp_system xtensa spi_flash)\nidf_component_register(\n"),
    ("                  esp_event esp_http_server lwip\n", "                  esp_event esp_http_server lwip ${more}\n"),
    ("    EMBED_TXTFILES ${embed})\n",
     "    EMBED_TXTFILES ${embed})\nif(CONFIG_AW_MEAS_PAGES)\n"
     "    target_link_libraries(${COMPONENT_LIB} INTERFACE \"-Wl,--wrap=esp_panic_handler\")\nendif()\n"),
])

edit("main/main.c", [
    ("#include \"net/aw_net.h\"\n", "#include \"net/aw_net.h\"\n#if CONFIG_AW_MEAS\n#include \"net/aw_meas.h\"\n#endif\n"),
    ("    aw_ota_boot_check();\n#endif\n", "    aw_ota_boot_check();\n#if CONFIG_AW_MEAS\n    aw_meas_start();\n#endif\n#endif\n"),
    ("        log_port();\n#if CONFIG_AW_NET\n",
     "        log_port();\n#if CONFIG_AW_NET\n#if CONFIG_AW_MEAS_PAGES\n        aw_meas_tick();\n"
     "        confirmed = 1; /* never by itself: any restart goes back to the firmware before (keep=1 changes that) */\n#endif\n"),
])

edit("main/net/aw_httpd.c", [
    ("#include \"aw_net.h\"\n", "#include \"aw_net.h\"\n#include \"sdkconfig.h\"\n#if CONFIG_AW_MEAS_PAGES\n#include \"aw_meas.h\"\n#endif\n"),
    ("    char js[420];\n    esp_ota_img_states_t st", "    char js[1400];\n    esp_ota_img_states_t st"),
    ("             (unsigned long)p.stats.sleeps, (unsigned long)p.stats.fifo_drop);\n"
     "    httpd_resp_set_type(req, \"application/json\");\n",
     "             (unsigned long)p.stats.sleeps, (unsigned long)p.stats.fifo_drop);\n"
     "#if CONFIG_AW_MEAS_PAGES\n    {\n        size_t at = strlen(js) - 1; /* over the closing brace */\n"
     "        int more = aw_meas_diag(js + at, sizeof(js) - at - 2);\n\n"
     "        strcpy(js + at + more, \"}\");\n    }\n#endif\n"
     "    httpd_resp_set_type(req, \"application/json\");\n"),
    ("void aw_httpd_start(void)\n{\n",
     "#if CONFIG_AW_MEAS_PAGES\n"
     "static esp_err_t h_meas(httpd_req_t *req) { return guard(req, true) ? aw_meas_get(req) : ESP_OK; }\n"
     "static esp_err_t h_meas_do(httpd_req_t *req) { return guard(req, true) ? aw_meas_do(req) : ESP_OK; }\n"
     "static esp_err_t h_meas_last(httpd_req_t *req) { return guard(req, true) ? aw_meas_last(req) : ESP_OK; }\n"
     "static esp_err_t h_meas_lastlog(httpd_req_t *req) { return guard(req, true) ? aw_meas_lastlog(req) : ESP_OK; }\n"
     "static esp_err_t h_meas_walk(httpd_req_t *req) { return guard(req, true) ? aw_meas_walk(req) : ESP_OK; }\n"
     "static esp_err_t h_meas_slot(httpd_req_t *req) { return guard(req, true) ? aw_meas_slot(req) : ESP_OK; }\n"
     "#endif\n\nvoid aw_httpd_start(void)\n{\n"),
    ("        {.uri = \"/*\", .method = HTTP_GET, .handler = h_other},\n",
     "#if CONFIG_AW_MEAS_PAGES\n"
     "        {.uri = \"/api/meas\", .method = HTTP_GET, .handler = h_meas},\n"
     "        {.uri = \"/api/meas/do\", .method = HTTP_POST, .handler = h_meas_do},\n"
     "        {.uri = \"/api/meas/last\", .method = HTTP_GET, .handler = h_meas_last},\n"
     "        {.uri = \"/api/meas/lastlog\", .method = HTTP_GET, .handler = h_meas_lastlog},\n"
     "        {.uri = \"/api/meas/walk\", .method = HTTP_GET, .handler = h_meas_walk},\n"
     "        {.uri = \"/api/meas/slot\", .method = HTTP_GET, .handler = h_meas_slot},\n"
     "#endif\n"
     "        {.uri = \"/*\", .method = HTTP_GET, .handler = h_other},\n"),
])
# the log ring 32,768 -> 8,192 (static memory, so the heap grows by the difference)
edit("main/net/aw_log.c", [("#define RING 32768\n", "#define RING 8192\n")])
print("apply.py: measuring pages added")
