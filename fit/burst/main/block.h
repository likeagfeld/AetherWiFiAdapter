        {
            /* Two names: aether.local, and the first firmware's aether-adapter.local as a second name. */
            const ip_event_got_ip_t *got = data;
            mdns_ip_addr_t addr = {0};

            addr.addr.type = ESP_IPADDR_TYPE_V4;
            addr.addr.u_addr.ip4.addr = got->ip_info.ip.addr;
            if (!mdns_started && mdns_init() == ESP_OK) {
                mdns_started = true;
                mdns_hostname_set("aether");
                mdns_instance_name_set("Aether WiFi Adapter");
                mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
                mdns_delegate_hostname_add("aether-adapter", &addr);
            } else if (mdns_started) {
                mdns_delegate_hostname_set_address("aether-adapter", &addr);
            }
        }
