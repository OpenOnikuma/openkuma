# OTA and the app link: what is implemented, what is proven

## Implemented and host-tested

`src/ok_ota.c` is the policy layer for firmware updates. It is transport
agnostic: BLE RCSP and USB both just hand it chunks.

| Rule | Enforced by | Test |
|---|---|---|
| never write the boot layer | `begin()` rejects `base < 0x1000` | `ota` case 1 |
| image must fit | `begin()` rejects `total > max_size` | oversized image |
| chunks are sequential | `offset != written` rejected | out-of-order chunk |
| every chunk is CRC-checked | CRC16-CCITT over the payload | bad crc |
| size is bounded | `written + len > total` rejected | oversized chunk |
| hash verified before commit | `verify()` callback + 16-byte BLAKE3 prefix | `ota rollback` |
| a failed session is not committed | state machine goes to FAILED | `ota rollback` |

Flash writes go through a callback, which is why the whole state machine is
tested on the host against a memory buffer. The firmware side plugs the vendor
flash write into the same callback.

## The RCSP bridge

`rcsp_user_cmd_recieve()` in
`apps/common/third_party_profile/jieli/rcsp/server_data_handle/rcsp_cmd_user.c`
is the vendor's documented customer extension point (`JL_OPCODE_CUSTOMER_USER`).
Our overlay replaces its body with: decode one request frame, dispatch through
`ok_app_rcsp_exchange()`, send one response frame. Malformed input answers with
a 0x7F NAK so the app can tell "unknown command" from "packet lost".

## Measured cost, and the current blocker

`RCSP_MODE` is off unless `CONFIG_APP_BT_ENABLE` is defined — the vendor gates
the whole RCSP stack behind that switch (the name is misleading; it is the app
protocol master switch).

| Config | app.bin | Fits 1 MiB image? |
|---|---:|---|
| RCSP off | 731 000 B | yes, 36 107 B free |
| RCSP on | 784 852 B | **no**, overflows by ~18 KB |

Enabling RCSP also exposed three vendor link gaps in this board configuration
(`ERROR_CODE_PIN_OR_KEY_MISSING` missing include, and two symbols from
subsystems that are not built: `music_task_dev_online_start`,
`soundcard_close`). The include is patched; the two symbols are stubbed with a
counter so a wrong assumption shows up in diagnostics rather than hiding.

## The build stamp: resolved, and it was a false alarm

The stamp was missing because the only consumer folded it: DEV_INFO computed
`(v[9]-'0')*16 + (v[11]-'0')`, which the optimiser turned into two constants and
then dropped the string array. The integration was alive; the test was wrong.

Fixed by making DEV_INFO copy the version string at runtime, which is also what
the app needs. After that the stamp appears in the descrambled image, which
proves the chain `board_init() -> ok_app_init() -> ok_app_rcsp_register() ->
h_dev_info -> ok_app_version()` is reachable in the shipped binary.

Rule taken from this: a build stamp must be *used at runtime* to be a stamp.
