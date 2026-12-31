/* made by apply_way.py from aw_way.html */
static const char WAY_PAGE[] =
    "<!doctype html><html lang=\"en\"><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Measuring build</title>\n"
    "<style>body{font:16px sans-serif;margin:16px;max-width:640px}button{margin:4px 4px 4px 0;padding:8px 12px}pre{white-space:pre-wrap}</style>\n"
    "<h1>Measuring build, not for players</h1>\n"
    "<p>One way to use the radio at a time. The adapter restarts after each choice.</p>\n"
    "<p><button data-b=\"way=off\">All off (as 0.2.0)</button><button data-b=\"way=20mhz\">20 MHz</button><button data-b=\"way=voice\">Pads in the voice queue</button><button data-b=\"way=send1\">Send without bundling</button><button data-b=\"way=take1\">Receive without bundling</button><button data-b=\"way=low\">Send with less power (8.5 dBm)</button><button data-b=\"way=portoff\">Saturn's port off (until the next start)</button><button data-b=\"way=bg\">Old WiFi only (802.11b/g)</button></p>\n"
    "<p><button data-b=\"echo=60\">Measure the router for 60 s</button><button data-b=\"air=20\">Listen to the channel for 20 s</button><button data-b=\"back=1\">Back to the other firmware</button></p>\n"
    "<p id=\"m\"></p><pre id=\"t\"></pre>\n"
    "<script>\n"
    "const m=document.getElementById(\"m\"),t=document.getElementById(\"t\");\n"
    "async function look(){try{t.textContent=JSON.stringify(await(await fetch(\"/api/way\")).json(),null,1)}catch(e){t.textContent=\"No answer.\"}}\n"
    "document.querySelectorAll(\"button\").forEach(b=>b.onclick=async()=>{m.textContent=\"...\";try{const r=await(await fetch(\"/api/way\",{method:\"POST\",headers:{\"X-Aether\":\"1\",\"Content-Type\":\"application/x-www-form-urlencoded\"},body:b.dataset.b})).json();m.textContent=r.msg||JSON.stringify(r)}catch(e){m.textContent=\"No answer.\"}look()});\n"
    "look();setInterval(look,3000);\n"
    "</script></html>\n";
