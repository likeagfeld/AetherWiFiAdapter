/* SPDX-License-Identifier: GPL-3.0-only
 * The hello line as the door itself accepts it (oracle.h: the door's aether_wifi_helper.py, check_hello), and the answers. */
#include "ae_door.h"
#include "at.h"
#include "oracle.h"

int main(void)
{
    char line[128], ver[16], why[16], host[64];
    unsigned port;
    for (int i = 0; i < COUNT(O_HELLO); i++) {
        int n = ae_door_hello(line, sizeof line, O_HELLO[i].fw, O_HELLO[i].id, O_HELLO[i].token);
        CHECK_EQ(n, strlen(O_HELLO[i].line));
        if (n > 0) CHECK_STR(line, O_HELLO[i].line);
        CHECK(n <= O_HELLO_MAX);
    }
    CHECK_EQ(ae_door_hello(line, sizeof line, "fw", "id", NULL), 12);
    CHECK_STR(line, "AWA 1 fw id\n");
    CHECK_EQ(ae_door_hello(line, sizeof line, "my fw\tv1", "id", "tok"), 22);      /* one word each, or the door would misread it */
    CHECK_STR(line, "AWA 1 my_fw_v1 id tok\n");
    CHECK_EQ(ae_door_hello(line, sizeof line, "", "id", NULL), -1);
    CHECK_EQ(ae_door_hello(line, sizeof line, "fw", "", NULL), -1);
    CHECK_EQ(ae_door_hello(line, sizeof line, "fw", "i d", NULL), -1);
    CHECK_EQ(ae_door_hello(line, sizeof line, "fw", "id", "to ken"), -1);
    CHECK_EQ(ae_door_hello(line, 12, "fw", "id", NULL), -1);                        /* needs 13 with the end zero */
    CHECK_EQ(ae_door_hello(line, 13, "fw", "id", NULL), 12);
    {   /* longer than the door reads: not sent */
        char fw[90]; memset(fw, 'v', 89); fw[89] = 0;
        CHECK_EQ(ae_door_hello(line, sizeof line, fw, "id", NULL), -1);
    }

    CHECK_EQ(ae_door_answer("AWH 1 8 OK", ver, sizeof ver, why, sizeof why), AE_DOOR_OK);
    CHECK_STR(ver, "8");
    CHECK_EQ(ae_door_answer("AWH 1 8 OK\r", ver, sizeof ver, why, sizeof why), AE_DOOR_OK);
    CHECK_EQ(ae_door_answer("AWH 1 12 NO token", ver, sizeof ver, why, sizeof why), AE_DOOR_NO);
    CHECK_STR(ver, "12"); CHECK_STR(why, "token");
    CHECK_EQ(ae_door_answer("AWH 1 8 NO wire", NULL, 0, why, sizeof why), AE_DOOR_NO);
    CHECK_STR(why, "wire");
    CHECK_EQ(ae_door_answer("AWH 1 8 NO", ver, sizeof ver, why, sizeof why), AE_DOOR_NO);
    CHECK_STR(why, "");
    CHECK_EQ(ae_door_answer("AWH 2 8 OK", ver, sizeof ver, why, sizeof why), AE_DOOR_BAD);
    CHECK_EQ(ae_door_answer("AWH 1 8 OKAY", ver, sizeof ver, why, sizeof why), AE_DOOR_BAD);
    CHECK_EQ(ae_door_answer("AWH 1 OK", ver, sizeof ver, why, sizeof why), AE_DOOR_BAD);
    CHECK_EQ(ae_door_answer("AWH 1 8 OK and more", ver, sizeof ver, why, sizeof why), AE_DOOR_BAD);
    CHECK_EQ(ae_door_answer("AWH 1 8", ver, sizeof ver, why, sizeof why), AE_DOOR_BAD);
    CHECK_EQ(ae_door_answer("AWA 1 8 OK", ver, sizeof ver, why, sizeof why), AE_DOOR_BAD);
    CHECK_EQ(ae_door_answer("", ver, sizeof ver, why, sizeof why), AE_DOOR_BAD);
    CHECK_EQ(ae_door_answer("HTTP/1.1 400 Bad Request", ver, sizeof ver, why, sizeof why), AE_DOOR_BAD);
    CHECK_EQ(ae_door_answer("AWH 1 123456789012345678901234567890 OK", ver, 4, why, sizeof why), AE_DOOR_OK);
    CHECK_STR(ver, "123");                                                          /* cut, never past the end */

    CHECK_EQ(ae_door_address("192.168.1.20", "", host, sizeof host, &port, 20031), 0);
    CHECK_STR(host, "192.168.1.20"); CHECK_EQ(port, 20031);
    CHECK_EQ(ae_door_address("pi.local", "20032", host, sizeof host, &port, 20031), 0);
    CHECK_STR(host, "pi.local"); CHECK_EQ(port, 20032);
    CHECK_EQ(ae_door_address(" pi.local:20040 ", NULL, host, sizeof host, &port, 20031), 0);
    CHECK_STR(host, "pi.local"); CHECK_EQ(port, 20040);
    CHECK_EQ(ae_door_address("pi.local:20040", "20032", host, sizeof host, &port, 20031), 0);
    CHECK_EQ(port, 20040);                                                          /* written with the address: that one */
    CHECK_EQ(ae_door_address("", "20032", host, sizeof host, &port, 20031), -1);
    CHECK_EQ(ae_door_address(NULL, NULL, host, sizeof host, &port, 20031), -1);
    CHECK_EQ(ae_door_address("pi.local:0", NULL, host, sizeof host, &port, 20031), -1);
    CHECK_EQ(ae_door_address("pi.local:70000", NULL, host, sizeof host, &port, 20031), -1);
    CHECK_EQ(ae_door_address("pi.local", "abc", host, sizeof host, &port, 20031), -1);
    CHECK_EQ(ae_door_address("bad host", NULL, host, sizeof host, &port, 20031), -1);
    CHECK_EQ(ae_door_address("a.very.long.name.example", NULL, host, 8, &port, 20031), -1);
    T_DONE("test_door");
}
