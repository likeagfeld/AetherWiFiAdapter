# SPDX-License-Identifier: GPL-3.0-only
"""Joins the modem side to a staged copy of the firmware source (after firmware-meas/tools/apply.py).
Usage: apply_modem.py <firmware dir>. A place that is not found exactly once stops the build."""
import sys

root = sys.argv[1]


def edit(path, pairs):
    p = root + "/" + path
    s = open(p, encoding="utf-8", newline="").read()
    for old, new in pairs:
        if s.count(old) != 1:
            sys.exit("apply_modem.py: %s: %d places for %r" % (path, s.count(old), old[:60]))
        s = s.replace(old, new)
    open(p, "w", encoding="utf-8", newline="\n").write(s)


edit("main/Kconfig.projbuild", [(
    "config AW_PINSET_P1\n",
    "config AW_MODEM\n    bool \"The modem side: SATURNET's link on the plug, the modem, classic calls\"\n"
    "    default n\n    depends on AW_NET\n\n"
    "config AW_MODEM_QUEUE_DOWN\n    int \"Bytes held toward the console (a power of two)\"\n    default 2048\n    depends on AW_MODEM\n\n"
    "config AW_MODEM_QUEUE_UP\n    int \"Bytes held from the console (a power of two)\"\n    default 512\n    depends on AW_MODEM\n\n"
    "config AW_MODEM_TITLES\n    int \"The helper's tables hold this many titles (0: the wire's most, 278)\"\n    default 64\n    depends on AW_MODEM\n\n"
    "config AW_MODEM_HELPER\n    bool \"The built-in helper answers its number at the modem's door\"\n    default y\n    depends on AW_MODEM\n\n"
    "config AW_MODEM_STAND\n    bool \"Measuring images only: a program on the home network may stand in the console's place\"\n"
    "    default n\n    depends on AW_MODEM\n\n"
    "config AW_LIVE_PORT\n    int \"The Aether page's who-is-playing board takes datagrams on this port (0: nothing is reported)\"\n    default 0\n    depends on AW_MODEM_HELPER\n\n"
    "config AW_LIVE_HOST\n    string \"The host of that board\"\n    default \"aetheronline.duckdns.org\"\n    depends on AW_MODEM_HELPER\n\n"
    "config AW_LEG\n    bool \"In a game the router is asked once a second: our WiFi's own round trip\"\n    default y\n    depends on AW_MODEM_HELPER\n\n"
    "config AW_HEAPWATCH\n    bool \"Measuring images only: the free memory's low point, looked at after every allocation\"\n    default n\n    depends on AW_MODEM_HELPER && HEAP_USE_HOOKS\n\n"
    "config AW_MM_KEEP\n    bool \"The matchmaker's connection is left standing and may carry questions in a game\"\n    default n\n    depends on AW_MODEM_HELPER && MBEDTLS_DYNAMIC_BUFFER\n\n"
    "config AW_SELF\n    bool \"The firmware looks for its own next version (aw_self.h)\"\n    default n\n    depends on AW_MODEM\n\n"
    "config AW_SELF_URL\n    string \"The signed file it looks at\"\n    default \"\"\n    depends on AW_SELF\n\n"
    "config AW_PINSET_P1\n")])

edit("main/CMakeLists.txt", [
    ("    set(embed \"web/index.html\")\n",
     "    set(embed \"web/index.html\")\n    if(CONFIG_AW_MODEM)\n        list(APPEND srcs \"net/aw_mchip.c\")\n    endif()\n    if(CONFIG_AW_SELF)\n        list(APPEND srcs \"net/aw_upd.c\")\n    endif()\n"),
])

edit("main/main.c", [
    ("    aw_port_start();\n", "    aw_port_start();\n#if CONFIG_AW_MODEM\n    aw_mchip_start();\n#endif\n"),
    ("        log_port();\n", "        log_port();\n#if CONFIG_AW_MODEM\n        aw_mchip_tick();\n#endif\n"),
    ("    aw_ota_boot_check();\n", "    aw_ota_boot_check();\n#if CONFIG_AW_SELF\n    aw_upd_start();\n#endif\n"),
    # a new version is noted as good by aw_upd.c (it knows of calls); a firmware without it does it here, not in a call
    ("        if (!confirmed && aw_httpd_running() && aw_wifi_ready() && ++healthy_s >= HEALTHY_AFTER_S) {\n",
     "#if CONFIG_AW_SELF\n        aw_upd_tick(aw_httpd_running() && aw_wifi_ready());\n        confirmed = 1;\n#endif\n"
     "        if (!confirmed && aw_httpd_running() && aw_wifi_ready() && ++healthy_s >= HEALTHY_AFTER_S && !aw_upload_hold()) {\n"),
    ("#include \"net/aw_net.h\"\n", "#include \"net/aw_net.h\"\n#include \"net/aw_upload.h\"\n#if CONFIG_AW_MODEM\n#include \"net/aw_mchip.h\"\n#endif\n#if CONFIG_AW_SELF\n#include \"net/aw_upd.h\"\n#endif\n"),
])

edit("main/aw_port.c", [
    ("#include \"soc/soc.h\"\n",
     "#include \"soc/soc.h\"\n#include \"sdkconfig.h\"\n#if CONFIG_AW_MODEM\n#include \"esp_rom_sys.h\"\n#include \"net/aw_mchip.h\"\n#endif\n"),
    ("static void IRAM_ATTR port_task(void *arg)\n",
     "#if CONFIG_AW_MODEM\n"
     "/* Set 0 is the plug: our link and SATURNET's share it (aw_share.h). D then, after the wait (4 us for SATURNET's games), U: enlace2.h:17-19. */\n"
     "static inline int IRAM_ATTR link_edge(int s, int th, int tr, uint32_t t_in)\n{\n"
     "    int r;\n\n    if (s) {\n        return aw_link_on_inputs(&links[s], th, tr);\n    }\n"
     "    r = aw_mchip_edge(th, tr);\n"
     "    if ((r & 3) == AW_WIRE_BIT) {\n        const aw_wire_t *w = aw_mchip_wire();\n\n"
     "        set_pin(sets[0].d1, w->ret);\n        esp_rom_delay_us(aw_mchip_settle());\n        set_pin(sets[0].d0, w->ack);\n"
     "        aw_mchip_answered(t_in, esp_cpu_get_cycle_count());\n"
     "    } else if ((r & 3) == AW_WIRE_REST) {\n        set_pin(sets[0].d1, 1);\n        set_pin(sets[0].d0, 1);\n    }\n"
     "    return r & AW_SHARE_LINK;\n}\n"
     "static inline int IRAM_ATTR link_idle(int s, uint32_t ticks, int th, int tr)\n{\n"
     "    int r;\n\n    if (s) {\n        return aw_link_poll(&links[s], ticks);\n    }\n"
     "    r = aw_mchip_idle(ticks, th, tr);\n"
     "    if ((r & 3) == AW_WIRE_REST) {\n        set_pin(sets[0].d1, 1);\n        set_pin(sets[0].d0, 1);\n    }\n"
     "    return r & AW_SHARE_LINK;\n}\n"
     "#else\n"
     "#define link_edge(s, th, tr, t) aw_link_on_inputs(&links[s], th, tr)\n"
     "#define link_idle(s, ticks, th, tr) aw_link_poll(&links[s], ticks)\n"
     "#endif\n\n"
     "static void IRAM_ATTR port_task(void *arg)\n"),
    ("        uint32_t in0 = REG_READ(GPIO_IN_REG);\n        uint32_t in1 = REG_READ(GPIO_IN1_REG);\n",
     "        uint32_t in1 = REG_READ(GPIO_IN1_REG);  /* TH, the clock, first, as SATURNET does: if it has moved, the data on TR stands since before */\n"
     "        uint32_t in0 = REG_READ(GPIO_IN_REG);\n"),
    ("                if (aw_link_on_inputs(&links[s], (int)level(in0, in1, sets[s].th),\n"
     "                                      (int)level(in0, in1, sets[s].tr))) {\n",
     "                if (link_edge(s, (int)level(in0, in1, sets[s].th), (int)level(in0, in1, sets[s].tr), t_in)) {\n"),
    ("                if (aw_link_poll(&links[s], t_in)) {\n",
     "                if (link_idle(s, t_in, (int)level(in0, in1, sets[s].th), (int)level(in0, in1, sets[s].tr))) {\n"),
    ("        aw_link_init(&links[s], gpio_get_level(p->th), gpio_get_level(p->tr), AW_CAP_TICKS_PER_US);\n",
     "        aw_link_init(&links[s], gpio_get_level(p->th), gpio_get_level(p->tr), AW_CAP_TICKS_PER_US);\n"
     "#if CONFIG_AW_MODEM\n        if (s == 0) {\n            aw_mchip_init(&links[0], AW_CAP_TICKS_PER_US * 1000u);\n        }\n#endif\n"),
])

# The log's ring and the line capture (8,192 B each) leave the byte memory, which a hosted game needs, for the memory that
# takes only whole words (aw_words.h; budget/BUDGET.md): the same sizes, the same pages.
edit("main/net/aw_log.c", [
    ("#include \"freertos/semphr.h\"\n", "#include \"freertos/semphr.h\"\n#include \"esp_heap_caps.h\"\n#include \"aw_words.h\"\n"),
    ("static char ring[RING];\nstatic size_t head, used;\n", "static aw_wring_t ring;\n"),
    ("        for (int i = 0; i < n; i++) {\n            ring[head] = line[i];\n            head = (head + 1) % RING;\n        }\n"
     "        used = used + (size_t)n > RING ? RING : used + (size_t)n;\n", "        aw_wring_put(&ring, line, (size_t)n);\n"),
    ("    lock = xSemaphoreCreateMutex();\n",
     "    aw_wring_init(&ring, heap_caps_malloc(RING, MALLOC_CAP_32BIT), RING);  /* prefers the word memory */\n    lock = xSemaphoreCreateMutex();\n"),
    ("    if (skip < used) {\n        size_t start = (head + RING - used + skip) % RING;\n        n = used - skip < cap ? used - skip : cap;\n"
     "        for (size_t i = 0; i < n; i++) {\n            out[i] = ring[(start + i) % RING];\n        }\n    }\n", "    n = aw_wring_copy(&ring, out, cap, skip);\n"),
])
edit("main/aw_port.h", [("const aw_cap_t *aw_port_capture_data(void);\n", "aw_cap_t aw_port_capture_at(int i);         /* record i, 0 to the count less 1 */\n")])
edit("main/aw_port.c", [
    ("#include \"soc/soc.h\"\n", "#include \"soc/soc.h\"\n#include \"esp_heap_caps.h\"\n#include \"aw_words.h\"\n"),
    ("static DRAM_ATTR aw_cap_t cap[AW_CAP_MAX];\n", "static DRAM_ATTR volatile uint32_t *cap;           /* AW_CAP_MAX records of two words, in word memory */\n"),
    ("                aw_cap_t *c = &cap[cap_n];\n                c->ticks = esp_cpu_get_cycle_count();\n"
     "                c->in = (uint8_t)((level(in0, in1, sets[0].th) << 1) | level(in0, in1, sets[0].tr));\n"
     "                c->out = (uint8_t)((links[0].out.tl << 4) | (links[0].out.d & 0xFu));\n"
     "                c->awake = links[0].awake;\n",
     "                aw_wrec_set(cap, cap_n, esp_cpu_get_cycle_count(), (level(in0, in1, sets[0].th) << 1) | level(in0, in1, sets[0].tr),\n"
     "                            (uint32_t)(links[0].out.tl << 4) | (links[0].out.d & 0xFu), links[0].awake);\n"),
    ("    cap_armed = NSETS > 0;\n", "    cap_armed = NSETS > 0 && cap != NULL;\n"),
    ("const aw_cap_t *aw_port_capture_data(void)\n{\n    return cap;\n}\n",
     "aw_cap_t aw_port_capture_at(int i)\n{\n    aw_cap_t c = {0};\n    uint8_t v[3];\n\n    if (cap != NULL && i >= 0 && i < AW_CAP_MAX) {\n"
     "        aw_wrec_get(cap, i, &c.ticks, v);\n        c.in = v[0]; c.out = v[1]; c.awake = v[2];\n    }\n    return c;\n}\n"),
    ("    xTaskCreatePinnedToCore(port_task,", "    cap = heap_caps_malloc(AW_CAP_MAX * AW_WREC_BYTES, MALLOC_CAP_32BIT);   /* not cleared: a memset may store bytes */\n    xTaskCreatePinnedToCore(port_task,"),
])
edit("main/net/aw_httpd.c", [
    ("    const aw_cap_t *c = aw_port_capture_data();\n", ""),
    ("    for (int i = 0; i < n; i++) {\n        len += snprintf(part + len, sizeof(part) - (size_t)len, \"%s[%lu,%u,%u,%u]\", i ? \",\" : \"\",\n"
     "                        (unsigned long)c[i].ticks, c[i].in, c[i].out, c[i].awake);\n",
     "    for (int i = 0; i < n; i++) {\n        aw_cap_t c = aw_port_capture_at(i);\n\n"
     "        len += snprintf(part + len, sizeof(part) - (size_t)len, \"%s[%lu,%u,%u,%u]\", i ? \",\" : \"\",\n"
     "                        (unsigned long)c.ticks, c.in, c.out, c.awake);\n"),
])

# No flash write while a call is up: it stops the port loop (commit 0e6574e has it in the product's own source; the base here is older)
FORM = "    if (!guard(req, true) || (n = read_form(req, body, sizeof(body))) < 0) {\n        return ESP_OK;\n    }\n"
ASKS = FORM.replace(" < 0) {", " < 0 || in_call(req)) {")
POST = "    if (!guard(req, true)) {\n        return ESP_OK;\n    }\n"
PASKS = POST.replace("true)) {", "true) || in_call(req)) {")
edit("main/net/aw_httpd.c", [
    ("static esp_err_t h_wifi(httpd_req_t *req)\n{\n",
     "extern int aw_upload_hold(void);\n/* Nothing is written to the flash while a call is up, for a write stops the port and the WiFi with it (aw_upload.h), and no\n * page restarts the adapter then. The button does: it is the way out. */\n"
     "static bool in_call(httpd_req_t *req)\n{\n    if (!aw_upload_hold()) {\n        return false;\n    }\n"
     "    answer(req, false, \"The Saturn is online. Do this after the game.\");\n    return true;\n}\n\n"
     "static esp_err_t h_wifi(httpd_req_t *req)\n{\n"),
] + [(FORM + x, ASKS + x) for x in ("    /* check the WiFi fields first", "    e = aw_portal_set_helper(", "    esp_fill_random(salt")]
  + [(POST + x, PASKS + x) for x in ("    aw_restart_soon();", "    aw_store_forget_wifi();")])

# the port's own counts stand still beside the modem: what the status page says of the Saturn comes from the modem's frames
edit("main/net/aw_httpd.c", [
    ("static esp_err_t h_status(httpd_req_t *req)\n{\n",
     "#if CONFIG_AW_MODEM\n#include \"aw_mchip.h\"\n#endif\nstatic esp_err_t h_status(httpd_req_t *req)\n{\n"),
    ("    s.frames = p.stats.frames;\n",
     "    s.frames = p.stats.frames;\n#if CONFIG_AW_MODEM\n    s.last_contact_ms = aw_mchip_console_ms(&s.frames);\n"
     "    s.port_linked = s.last_contact_ms >= 0 && s.last_contact_ms < 15000;   /* as aw_call.h's AW_CALL_UNSEEN_MS */\n#endif\n"),
])
edit("main/net/aw_httpd.c", [
    ("void aw_httpd_start(void)\n{\n",
     "#if CONFIG_AW_MODEM\n#include \"aw_mchip.h\"\n"
     "static esp_err_t h_modem(httpd_req_t *req) { return guard(req, true) ? aw_mchip_get(req) : ESP_OK; }\n"
     "static esp_err_t h_modem_reset(httpd_req_t *req) { return guard(req, true) ? aw_mchip_reset(req) : ESP_OK; }\n"
     "static esp_err_t h_modem_end(httpd_req_t *req) { return guard(req, true) ? aw_mchip_end(req) : ESP_OK; }\n"
     "static esp_err_t h_modem_wait(httpd_req_t *req) { return guard(req, true) ? aw_mchip_wait(req) : ESP_OK; }\n"
     "#if CONFIG_AW_MODEM_STAND\n"
     "static esp_err_t h_modem_stand(httpd_req_t *req) { return guard(req, true) ? aw_mchip_stand(req) : ESP_OK; }\n"
     "#ifdef P2_CTL\nstatic esp_err_t h_modem_pad(httpd_req_t *req) { return guard(req, true) ? aw_mchip_pad(req) : ESP_OK; }\n#endif\n"
     "#endif\n"
     "static esp_err_t h_modem_name(httpd_req_t *req)\n{\n    char body[80], name[40];\n    int n, k, r;\n\n"
     "    if (!guard(req, true) || (n = read_form(req, body, sizeof(body))) < 0) {\n        return ESP_OK;\n    }\n"
     "    k = aw_form_get(body, (size_t)n, \"name\", name, sizeof(name));\n"
     "    r = k < 0 ? -1 : aw_mchip_name(name, (size_t)k);\n"
     "    return answer(req, r == 0, r == 0 ? \"Saved. Used from your next connection.\" :\n"
     "                  r == -2 ? \"This firmware has no built-in helper.\" : \"Use 1 to 12 letters, digits, spaces or . ! ? _ -\");\n}\n"
     "#endif\n"
     "#if CONFIG_AW_SELF\n#include \"aw_upd.h\"\n"
     "static esp_err_t h_self_get(httpd_req_t *req) { return guard(req, true) ? aw_upd_get(req) : ESP_OK; }\n"
     "static esp_err_t h_self_post(httpd_req_t *req)\n{\n    char body[40];\n    int n;\n\n"
     "    if (!guard(req, true) || (n = read_form(req, body, sizeof(body))) < 0 || in_call(req)) {\n        return ESP_OK;\n    }\n"
     "    return aw_upd_post(req, body, (size_t)n);\n}\n#endif\n"
     "\nvoid aw_httpd_start(void)\n{\n"),
    ("        {.uri = \"/*\", .method = HTTP_GET, .handler = h_other},\n",
     "#if CONFIG_AW_SELF\n        {.uri = \"/api/self\", .method = HTTP_GET, .handler = h_self_get},\n"
     "        {.uri = \"/api/self\", .method = HTTP_POST, .handler = h_self_post},\n#endif\n"
     "#if CONFIG_AW_MODEM\n"
     "        {.uri = \"/api/modem\", .method = HTTP_GET, .handler = h_modem},\n"
     "        {.uri = \"/api/modem/reset\", .method = HTTP_POST, .handler = h_modem_reset},\n"
     "        {.uri = \"/api/modem/end\", .method = HTTP_POST, .handler = h_modem_end},\n"
     "        {.uri = \"/api/modem/wait\", .method = HTTP_POST, .handler = h_modem_wait},\n"
     "        {.uri = \"/api/modem/name\", .method = HTTP_POST, .handler = h_modem_name},\n"
     "#if CONFIG_AW_MODEM_STAND\n"
     "        {.uri = \"/api/modem/stand\", .method = HTTP_POST, .handler = h_modem_stand},\n"
     "#ifdef P2_CTL\n        {.uri = \"/api/modem/pad\", .method = HTTP_POST, .handler = h_modem_pad},\n#endif\n"
     "#endif\n"
     "#endif\n"
     "        {.uri = \"/*\", .method = HTTP_GET, .handler = h_other},\n"),
])
print("apply_modem.py: the modem side joined")
