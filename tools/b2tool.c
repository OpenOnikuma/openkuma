// b2tool - minimal JieLi BR28 UBOOT dumper/flasher (C, no deps)
// Usage:
//   b2tool info [dev]
//   b2tool dump <out.bin> [size] [loader] [dev]
//   b2tool read <addr> <len> [dev]
//   b2tool flashread <addr> <len> [loader] [dev]
//   b2tool flashwrite <image.bin> [loader] [dev]
//   b2tool verify <image.bin> [loader] [dev]
//   b2tool reset [loader] [dev]
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <scsi/sg.h>

#define DEFAULT_DEV "/dev/sg1"
#define DEFAULT_LOADER "/tmp/jl-uboot-tool/data/loaderblobs/usb/br28loader.bin"
#define LOADER_ADDR 0x120000u
#define LOADER_ARG 1

static void be16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }
static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

static uint16_t crc16(const uint8_t *d, size_t n) {
    uint16_t crc = 0;
    for (size_t i = 0; i < n; i++) {
        crc ^= (uint16_t)d[i] << 8;
        for (int j = 0; j < 8; j++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

static int sg_xfer(int fd, const uint8_t *cdb, int cdblen, void *buf, size_t len, int dir, int timeout_ms, int allow_host_err) {
    uint8_t sense[64];
    struct sg_io_hdr io;
    memset(&io, 0, sizeof(io));
    memset(sense, 0, sizeof(sense));
    io.interface_id = 'S';
    io.cmd_len = cdblen;
    io.cmdp = (unsigned char *)cdb;
    io.mx_sb_len = sizeof(sense);
    io.sbp = sense;
    io.dxfer_direction = dir;
    io.dxfer_len = len;
    io.dxferp = buf;
    io.timeout = timeout_ms;
    if (ioctl(fd, SG_IO, &io) < 0) {
        fprintf(stderr, "ioctl(SG_IO): %s\n", strerror(errno));
        return -1;
    }
    if (io.status != 0 || io.driver_status != 0) {
        fprintf(stderr, "sg error: status=%d host=%d driver=%d sense=%02x/%02x/%02x\n",
                io.status, io.host_status, io.driver_status, sense[2], sense[12], sense[13]);
        return -1;
    }
    if (io.host_status != 0 && !allow_host_err) {
        fprintf(stderr, "host error: %d\n", io.host_status);
        return -1;
    }
    return 0;
}

static int mk16(uint16_t op, const uint8_t *args, int alen, uint8_t cdb[16]) {
    if (2 + alen > 16) return -1;
    cdb[0] = op >> 8; cdb[1] = op;
    memcpy(cdb + 2, args, alen);
    memset(cdb + 2 + alen, 0xff, 16 - 2 - alen);
    return 0;
}

static int inquiry(int fd, char vendor[9], char product[17]) {
    uint8_t cdb[6] = {0x12, 0, 0, 0, 36, 0};
    uint8_t buf[36];
    memset(buf, 0, sizeof(buf));
    if (sg_xfer(fd, cdb, 6, buf, sizeof(buf), SG_DXFER_FROM_DEV, 3000, 0) < 0) return -1;
    memcpy(vendor, buf + 8, 8); vendor[8] = 0;
    memcpy(product, buf + 16, 16); product[16] = 0;
    for (int i = 7; i >= 0 && vendor[i] == ' '; i--) vendor[i] = 0;
    for (int i = 15; i >= 0 && product[i] == ' '; i--) product[i] = 0;
    return 0;
}

static int mem_read(int fd, uint32_t addr, uint8_t *buf, uint16_t len) {
    uint8_t args[6], cdb[16];
    be32(args, addr); be16(args + 4, len);
    mk16(0xFD07, args, 6, cdb);
    return sg_xfer(fd, cdb, 16, buf, len, SG_DXFER_FROM_DEV, 5000, 0);
}

static int flash_read(int fd, uint32_t addr, uint8_t *buf, uint16_t len) {
    uint8_t args[6], cdb[16];
    be32(args, addr); be16(args + 4, len);
    mk16(0xFD05, args, 6, cdb);
    return sg_xfer(fd, cdb, 16, buf, len, SG_DXFER_FROM_DEV, 5000, 0);
}

static int mem_write(int fd, uint32_t addr, const uint8_t *data, uint16_t len) {
    uint8_t args[9], cdb[16];
    be32(args, addr); be16(args + 4, len); args[6] = 0;
    uint16_t c = crc16(data, len);
    args[7] = c & 0xff; args[8] = c >> 8;
    mk16(0xFB06, args, 9, cdb);
    return sg_xfer(fd, cdb, 16, (void *)data, len, SG_DXFER_TO_DEV, 5000, 0);
}

static int mem_jump(int fd, uint32_t addr, uint16_t arg) {
    uint8_t args[6], cdb[16];
    be32(args, addr); be16(args + 4, arg);
    mk16(0xFB08, args, 6, cdb);
    return sg_xfer(fd, cdb, 16, NULL, 0, SG_DXFER_NONE, 15000, 1);
}

static int flash_erase_sector(int fd, uint32_t addr) {
    uint8_t args[4], cdb[16];
    be32(args, addr);
    mk16(0xFB01, args, 4, cdb);
    return sg_xfer(fd, cdb, 16, NULL, 0, SG_DXFER_NONE, 30000, 0);
}

static int flash_erase_block(int fd, uint32_t addr) {
    uint8_t args[4], cdb[16];
    be32(args, addr);
    mk16(0xFB00, args, 4, cdb);
    return sg_xfer(fd, cdb, 16, NULL, 0, SG_DXFER_NONE, 30000, 0);
}

static int flash_write(int fd, uint32_t addr, const uint8_t *data, uint16_t len) {
    uint8_t args[9], cdb[16];
    be32(args, addr); be16(args + 4, len); args[6] = 0;
    uint16_t c = crc16(data, len);
    args[7] = c & 0xff; args[8] = c >> 8;
    mk16(0xFB04, args, 9, cdb);
    return sg_xfer(fd, cdb, 16, (void *)data, len, SG_DXFER_TO_DEV, 15000, 0);
}

static int run_app(int fd, uint32_t arg) {
    uint8_t args[4], cdb[16];
    be32(args, arg);
    mk16(0xFC0C, args, 4, cdb);
    return sg_xfer(fd, cdb, 16, NULL, 0, SG_DXFER_NONE, 5000, 1);
}

static int usb_buffer_size(int fd) {
    uint8_t resp[8], cdb[16];
    memset(resp, 0, sizeof(resp));
    mk16(0xFC14, NULL, 0, cdb);
    if (sg_xfer(fd, cdb, 16, resp, sizeof(resp), SG_DXFER_FROM_DEV, 3000, 0) < 0) return 512;
    uint32_t n = ((uint32_t)resp[0] << 24) | ((uint32_t)resp[1] << 16) |
                 ((uint32_t)resp[2] << 8) | resp[3];
    if (n < 64 || n > 65536) return 512;
    return (int)n;
}

static int load_loader(int fd, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return -1; }
    uint8_t block[512];
    uint32_t addr = LOADER_ADDR;
    size_t n, total = 0;
    fprintf(stderr, "uploading loader");
    while ((n = fread(block, 1, sizeof(block), f)) > 0) {
        if (mem_write(fd, addr, block, (uint16_t)n) < 0) {
            fprintf(stderr, "\nmem_write failed at 0x%x\n", addr);
            fclose(f); return -1;
        }
        addr += (uint32_t)n; total += n;
        if ((total & 0x0fff) < 512) fprintf(stderr, ".");
    }
    fclose(f);
    fprintf(stderr, "\nloader %zu bytes at 0x%x, jump arg=%d\n", total, LOADER_ADDR, LOADER_ARG);
    // The jump response can be a DID_ERROR because the loader takes over the MSC hook; that is expected.
    mem_jump(fd, LOADER_ADDR, LOADER_ARG);
    usleep(200000);
    return 0;
}

static int ensure_loader(int fd, const char *loader) {
    uint8_t buf[256];
    if (flash_read(fd, 0, buf, 256) == 0) {
        fprintf(stderr, "loader already active\n");
        return 0;
    }
    fprintf(stderr, "loader not active, uploading\n");
    if (load_loader(fd, loader) < 0) return -1;
    if (flash_read(fd, 0, buf, 256) < 0) {
        fprintf(stderr, "flash read still failing after loader\n");
        return -1;
    }
    return 0;
}

static void hexdump(const uint8_t *d, size_t n, uint32_t base) {
    for (size_t i = 0; i < n; i += 16) {
        printf("%08x  ", base + (uint32_t)i);
        for (size_t j = 0; j < 16; j++) {
            if (i + j < n) printf("%02x ", d[i + j]); else printf("   ");
        }
        printf(" |");
        for (size_t j = 0; j < 16 && i + j < n; j++) {
            uint8_t c = d[i + j];
            putchar(c >= 32 && c < 127 ? c : '.');
        }
        printf("|\n");
    }
}

static int cmd_flashwrite(int fd, const char *path, const char *loader, int do_verify,
                          uint32_t from, uint32_t to) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 1; }
    if (fseek(f, 0, SEEK_END) != 0) { perror("fseek"); fclose(f); return 1; }
    long fsize = ftell(f);
    if (fsize <= 0) { fprintf(stderr, "empty image\n"); fclose(f); return 1; }
    rewind(f);

    uint8_t *img = malloc((size_t)fsize);
    if (!img) { fclose(f); return 1; }
    if (fread(img, 1, (size_t)fsize, f) != (size_t)fsize) { perror("fread"); free(img); fclose(f); return 1; }
    fclose(f);

    if (ensure_loader(fd, loader) < 0) { free(img); return 1; }

    uint32_t size = (uint32_t)fsize;
    if (from >= to || to > size) {
        fprintf(stderr, "bad range 0x%x..0x%x (image is 0x%x)\n", from, to, size);
        free(img); return 1;
    }
    fprintf(stderr, "erasing 0x%x..0x%x\n", from, to);
    for (uint32_t addr = from; addr < to; addr += 0x1000) {
        int ok = 0;
        int big = ((addr & 0xffff) == 0) && (to - addr >= 0x10000);
        for (int retry = 0; retry < 3 && !ok; retry++) {
            if (big ? (flash_erase_block(fd, addr) == 0) : (flash_erase_sector(fd, addr) == 0)) ok = 1;
            else usleep(20000);
        }
        if (!ok) { fprintf(stderr, "\nerase failed at 0x%x\n", addr); free(img); return 1; }
        if (big) addr += 0xf000;
        if ((addr & 0xffff) == 0) fprintf(stderr, "\r%u/%u KiB", addr >> 10, size >> 10);
    }
    fprintf(stderr, "\rase erase done      \n");

    int chunk = usb_buffer_size(fd);
    if (chunk > 0x1000) chunk = 0x1000;
    fprintf(stderr, "writing (chunk %d)\n", chunk);
    for (uint32_t addr = from; addr < to; addr += (uint32_t)chunk) {
        uint16_t n = (uint16_t)((to - addr) < (uint32_t)chunk ? (to - addr) : (uint32_t)chunk);
        int ok = 0;
        for (int retry = 0; retry < 3 && !ok; retry++) {
            if (flash_write(fd, addr, img + addr, n) == 0) ok = 1;
            else usleep(20000);
        }
        if (!ok) { fprintf(stderr, "\nwrite failed at 0x%x\n", addr); free(img); return 1; }
        if ((addr & 0xffff) == 0) fprintf(stderr, "\r%u/%u KiB", addr >> 10, size >> 10);
    }
    fprintf(stderr, "\rwrote %u bytes      \n", to - from);

    if (!do_verify) { free(img); return 0; }

    fprintf(stderr, "verifying\n");
    uint8_t *rb = malloc((size_t)chunk);
    if (!rb) { free(img); return 1; }
    for (uint32_t addr = from; addr < to; addr += (uint32_t)chunk) {
        uint16_t n = (uint16_t)((to - addr) < (uint32_t)chunk ? (to - addr) : (uint32_t)chunk);
        int ok = 0;
        for (int retry = 0; retry < 3 && !ok; retry++) {
            if (flash_read(fd, addr, rb, n) == 0) ok = 1;
            else usleep(20000);
        }
        if (!ok) { fprintf(stderr, "\nverify read failed at 0x%x\n", addr); free(rb); free(img); return 1; }
        if (memcmp(rb, img + addr, n) != 0) {
            fprintf(stderr, "\nverify mismatch at 0x%x\n", addr);
            for (uint16_t i = 0; i < n; i++)
                if (rb[i] != img[addr + i]) { fprintf(stderr, "  first diff at 0x%x: flash=%02x image=%02x\n", addr + i, rb[i], img[addr + i]); break; }
            free(rb); free(img); return 1;
        }
        if ((addr & 0xffff) == 0) fprintf(stderr, "\r%u/%u KiB", addr >> 10, size >> 10);
    }
    fprintf(stderr, "\rverify OK (%u bytes)\n", to - from);
    free(rb); free(img);
    return 0;
}

static int cmd_reset(int fd, const char *loader) {
    if (ensure_loader(fd, loader) < 0) return 1;
    fprintf(stderr, "reset\n");
    run_app(fd, 1);
    return 0;
}

static int cmd_info(int fd) {
    char v[9], p[17];
    if (inquiry(fd, v, p) < 0) return 1;
    printf("inquiry: vendor='%s' product='%s'\n", v, p);
    uint8_t mem[64];
    if (mem_read(fd, 0, mem, sizeof(mem)) == 0) {
        printf("mem[0..64]:\n"); hexdump(mem, sizeof(mem), 0);
    }
    uint8_t fl[256];
    if (flash_read(fd, 0, fl, sizeof(fl)) == 0) {
        printf("flash[0..256]:\n"); hexdump(fl, sizeof(fl), 0);
    } else {
        printf("flash read: loader not active\n");
    }
    return 0;
}

static int cmd_dump(int fd, const char *out, uint32_t size, const char *loader) {
    if (ensure_loader(fd, loader) < 0) return 1;
    FILE *f = fopen(out, "wb");
    if (!f) { perror(out); return 1; }
    uint8_t buf[512];
    for (uint32_t addr = 0; addr < size; addr += sizeof(buf)) {
        int ok = 0;
        for (int retry = 0; retry < 3 && !ok; retry++) {
            if (flash_read(fd, addr, buf, sizeof(buf)) == 0) ok = 1;
            else usleep(20000);
        }
        if (!ok) {
            fprintf(stderr, "\nread failed at 0x%x\n", addr);
            fclose(f); return 1;
        }
        if (fwrite(buf, 1, sizeof(buf), f) != sizeof(buf)) { perror("fwrite"); fclose(f); return 1; }
        if ((addr & 0xffff) == 0) fprintf(stderr, "\r%u/%u KiB", addr >> 10, size >> 10);
    }
    fclose(f);
    fprintf(stderr, "\rdone: %s (%u bytes)\n", out, size);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s info [dev] | dump <out> [size] [loader] [dev] | read <addr> <len> [dev] | flashread <addr> <len> [loader] [dev] | flashwrite <image> [loader] [dev] | flashapp <image> <end_hex> [loader] [dev] | verify <image> [loader] [dev] | reset [loader] [dev]\n", argv[0]);
        return 2;
    }
    const char *cmd = argv[1];
    const char *dev = DEFAULT_DEV;
    if (!strcmp(cmd, "info")) {
        if (argc > 2) dev = argv[2];
        int fd = open(dev, O_RDWR);
        if (fd < 0) { perror(dev); return 1; }
        int rc = cmd_info(fd);
        close(fd); return rc;
    }
    if (!strcmp(cmd, "dump")) {
        if (argc < 3) { fprintf(stderr, "dump <out> [size] [loader] [dev]\n"); return 2; }
        const char *out = argv[2];
        uint32_t size = argc > 3 ? (uint32_t)strtoul(argv[3], NULL, 0) : 1024u * 1024u;
        const char *loader = argc > 4 ? argv[4] : DEFAULT_LOADER;
        if (argc > 5) dev = argv[5];
        int fd = open(dev, O_RDWR);
        if (fd < 0) { perror(dev); return 1; }
        int rc = cmd_dump(fd, out, size, loader);
        close(fd); return rc;
    }
    if (!strcmp(cmd, "read") || !strcmp(cmd, "flashread")) {
        if (argc < 4) { fprintf(stderr, "%s <addr> <len> [dev]\n", cmd); return 2; }
        uint32_t addr = (uint32_t)strtoul(argv[2], NULL, 0);
        uint16_t len = (uint16_t)strtoul(argv[3], NULL, 0);
        if (argc > 4) dev = argv[4];
        int fd = open(dev, O_RDWR);
        if (fd < 0) { perror(dev); return 1; }
        uint8_t *buf = malloc(len);
        if (!buf) return 1;
        int rc = (!strcmp(cmd, "read") ? mem_read(fd, addr, buf, len) : flash_read(fd, addr, buf, len));
        if (rc == 0) hexdump(buf, len, addr);
        free(buf); close(fd); return rc;
    }
    if (!strcmp(cmd, "flashwrite") || !strcmp(cmd, "verify")) {
        if (argc < 3) { fprintf(stderr, "%s <image.bin> [loader] [dev]\n", cmd); return 2; }
        const char *path = argv[2];
        const char *loader = argc > 3 ? argv[3] : DEFAULT_LOADER;
        if (argc > 4) dev = argv[4];
        FILE *f = fopen(path, "rb");
        if (!f) { perror(path); return 1; }
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fclose(f);
        if (n <= 0) { fprintf(stderr, "empty image\n"); return 1; }
        int fd = open(dev, O_RDWR);
        if (fd < 0) { perror(dev); return 1; }
        int rc = cmd_flashwrite(fd, path, loader, 1, 0, (uint32_t)n);
        close(fd); return rc;
    }
    /* App-only update: rewrites 0x1000..end and never touches the boot layer,
     * VM, BTIF or key_mac. The boot layer is what bricks a device; leaving it
     * unerased means a power cut mid-update still leaves a bootable ROM. */
    if (!strcmp(cmd, "flashapp")) {
        if (argc < 4) { fprintf(stderr, "flashapp <image.bin> <end_hex> [loader] [dev]\n"); return 2; }
        const char *path = argv[2];
        uint32_t to = (uint32_t)strtoul(argv[3], NULL, 0);
        const char *loader = argc > 4 ? argv[4] : DEFAULT_LOADER;
        if (argc > 5) dev = argv[5];
        int fd = open(dev, O_RDWR);
        if (fd < 0) { perror(dev); return 1; }
        int rc = cmd_flashwrite(fd, path, loader, 1, 0x1000, to);
        close(fd); return rc;
    }
    if (!strcmp(cmd, "reset")) {
        const char *loader = argc > 2 ? argv[2] : DEFAULT_LOADER;
        if (argc > 3) dev = argv[3];
        int fd = open(dev, O_RDWR);
        if (fd < 0) { perror(dev); return 1; }
        int rc = cmd_reset(fd, loader);
        close(fd); return rc;
    }
    fprintf(stderr, "unknown command '%s'\n", cmd);
    return 2;
}
