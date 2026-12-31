# SPDX-License-Identifier: GPL-3.0-only
"""The upload of this tree (60 s for a long body, pieces that can be sent again) put into a copy of an older
firmware source, so that every image built from that copy can itself take the next upload patiently.
Usage: apply_upload.py <this tree's firmware dir> <the copy's firmware dir>
       apply_upload.py --page <index.html>      (only the page's script: used once on this tree's own page)
Every change is one exact place; a place not found exactly once stops the build."""
import shutil, sys

PAGE_OLD_HEAD = 'var p=$("prog"),b=e.target.querySelector("button");b.disabled=true;\n'
PAGE_OLD_TAIL = '}).catch(function(x){b.disabled=false;say(x.message||"The adapter did not answer.",true)})});\nfunction t(i,v)'
PAGE_NEW = '''var p=$("prog"),b=e.target.querySelector("button"),N=65536,tries=0;b.disabled=true;
function stop(m,bad){b.disabled=false;p.style.display="none";say(m,bad)}
function from(j){return j.total==f.size?j.have:0}
function next(j){if(j.done){stop(j.msg,false);return}
if(j.ok||j.again){if(j.ok)tries=0;else if(++tries>40){stop(j.msg,true);return}
p.value=100*from(j)/f.size;setTimeout(function(){piece(from(j))},j.ok?0:2000);return}
stop(j.msg,true)}
function ask(){if(++tries>40){stop("The upload stopped. The adapter keeps its current firmware.",true);return}
setTimeout(function(){fetch("/api/update",{headers:{"X-Aether":"1"}}).then(function(r){return r.json()}).then(function(j){piece(from(j))}).catch(ask)},3000)}
function piece(at){fetch("/api/update?off="+at+"&total="+f.size,{method:"POST",headers:{"X-Aether":"1","Content-Type":"application/octet-stream"},body:f.slice(at,Math.min(at+N,f.size))}).then(function(r){if(r.status==401)throw new Error("Wrong adapter password.");return r.json()}).then(next).catch(function(x){if(x&&x.message=="Wrong adapter password.")stop(x.message,true);else ask()})}
post("/api/auth","").then(function(){p.style.display="block";p.value=0;piece(0)
'''
TAIL_NEW = '''    uploading = true;
    e = (int)aw_upload_post(req);       /* whole or in pieces; it answers */
    uploading = false;
    (void)version;
    (void)msg;
    return (esp_err_t)e;
}

static esp_err_t h_update_get(httpd_req_t *req) { return guard(req, true) ? aw_upload_get(req) : ESP_OK; }
'''


def cut(path, start, end, new):
    """the text from `start` through `end`, each found exactly once and in that order, becomes `new`"""
    s = open(path, encoding="utf-8", newline="").read()
    if s.count(start) != 1 or s.count(end) != 1 or s.index(end) < s.index(start):
        sys.exit("apply_upload.py: %s: %d and %d places for %r .. %r" % (path, s.count(start), s.count(end), start[:50], end[:50]))
    s = s[:s.index(start)] + new + s[s.index(end) + len(end):]
    open(path, "w", encoding="utf-8", newline="\n").write(s)


def once(path, old, new):
    cut(path, old, old, new)


def page(path):
    cut(path, PAGE_OLD_HEAD, PAGE_OLD_TAIL, PAGE_NEW + PAGE_OLD_TAIL)


if sys.argv[1] == "--page":
    page(sys.argv[2])
    sys.exit(0)
src, dst = sys.argv[1], sys.argv[2]
for f in ("components/aw_core/aw_pieces.c", "components/aw_core/include/aw_pieces.h", "components/aw_core/include/aw_layout.h", "main/net/aw_upload.c",
          "main/net/aw_upload.h", "main/net/aw_ota.c"):
    shutil.copyfile(src + "/" + f, dst + "/" + f)
once(dst + "/main/net/aw_net.h", 'void aw_ota_confirm(void);             /* call once the firmware proved healthy */\n', 'int aw_ota_confirm(void);              /* call once the firmware proved healthy; 0: noted */\nint aw_ota_on_trial(void);             /* 1: it was not yet */\n')
once(dst + "/components/aw_core/aw_update.c", 'return "not Aether WiFi Adapter firmware";', 'return "not a firmware for this adapter and the way it was installed";')
once(dst + "/components/aw_core/CMakeLists.txt", '"aw_update.c" "aw_portal.c"', '"aw_update.c" "aw_pieces.c" "aw_portal.c"')
once(dst + "/main/CMakeLists.txt", '"net/aw_ota.c" "net/aw_log.c"', '"net/aw_ota.c" "net/aw_upload.c" "net/aw_log.c"')
h = dst + "/main/net/aw_httpd.c"
once(h, '#include "aw_update.h"\n', '#include "aw_update.h"\n#include "aw_upload.h"\n')
# the older handler's own reading (the server's 10 s for any body) goes; the checks before it stay
cut(h, "    uploading = true;\n    e = aw_ota_receive(", "    return answer(req, true, msg);\n}\n", TAIL_NEW)
once(h, '        {.uri = "/api/update", .method = HTTP_POST, .handler = h_update},\n',
     '        {.uri = "/api/update", .method = HTTP_POST, .handler = h_update},\n'
     '        {.uri = "/api/update", .method = HTTP_GET, .handler = h_update_get},\n')
page(dst + "/main/web/index.html")
print("apply_upload.py: the upload of this tree is in " + dst)
