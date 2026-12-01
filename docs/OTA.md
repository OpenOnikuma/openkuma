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

## What is NOT proven

The build stamp (`ok_fw_version = "OpenKuma 0.4.1"`) is **not present** in the
linked `.text`. That means the `ok_app_init()` call in `board_init()` is not
surviving into the image, so the layer is linked but currently dead code.

This is the open defect. The next diagnostic is a deliberate undefined-symbol
test: rename `ok_app_init` to a name that does not exist and confirm the link
fails. If it links anyway, the call site is not the file being compiled; if it
fails, the call is there and the elimination happens later, in LTO.

Until that is resolved, the honest status of the firmware is: builds, packs,
passes CRC and boot-layer checks, host tests green — but the OpenKuma layer is
not demonstrably executing.
