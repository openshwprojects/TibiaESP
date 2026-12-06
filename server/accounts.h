/*
 * accounts.h - account and character table with dynamic registration & persistence.
 */
#ifndef TIBIAESP_ACCOUNTS_H
#define TIBIAESP_ACCOUNTS_H

#include <stdint.h>

#define DEFAULT_ACCOUNT_COUNT 4
#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
#define ACCOUNT_COUNT         64
#else
#define ACCOUNT_COUNT         1040
#endif

struct AccountRecord {
    uint16_t player_index;
    uint32_t number;
    const char* character;
    uint32_t creature_id;
    uint8_t look_head;
    uint8_t look_body;
    uint8_t look_legs;
    uint8_t look_feet;
};

void accounts_init(const char* map_root);
void accounts_wipe_to_defaults(void);
void accounts_set_batch_mode(int batch);
int  accounts_active_count(void);

const AccountRecord* account_by_number(uint32_t number);
int                  account_list_by_number(uint32_t number,
                                            const AccountRecord** out_records,
                                            int max_out);
const AccountRecord* account_by_index(uint16_t index);
const AccountRecord* account_by_name(const char* character);
const AccountRecord* account_authenticate(uint32_t number,
                                          const char* password);
const AccountRecord* account_authenticate_character(uint32_t number,
                                                    const char* password,
                                                    const char* character);
/* Login throttling shared by the login and game servers. check returns
 * the message to show when the address or account is blocked, else 0. */
const char* login_guard_check(const char* peer_ip, uint32_t account, uint32_t now_ms);
void        login_guard_result(const char* peer_ip, uint32_t account,
                               int success, uint32_t now_ms);

const AccountRecord* account_create(uint32_t number,
                                    const char* password,
                                    const char* character,
                                    char* err_buf,
                                    int err_cap);

#endif /* TIBIAESP_ACCOUNTS_H */
