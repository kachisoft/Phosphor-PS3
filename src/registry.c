#include "registry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __PPU__
#include <sys/file.h>
#include "log.h"
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

enum {
    KEY_START = 0x10,
    KEY_END = 0xfff0,
    VALUE_START = 0x10000,
    VALUE_END = 0x20000,
    REGISTRY_SIZE = 0x40000,
    KEY_HEADER = 5,
    VALUE_HEADER = 9
};

static const uint8_t marker[] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee};
static const uint8_t signature[] = {0xbc, 0xad, 0xad, 0xbc};
static const char tv_key[] = "/setting/display/tvSystem";

static unsigned be16(const uint8_t *p)
{
    return ((unsigned)p[0] << 8) | p[1];
}

static enum registry_result invalid_record(const char *reason, size_t position)
{
#ifdef __PPU__
    log_value(reason, position);
#else
    (void)reason;
    (void)position;
#endif
    return REGISTRY_INVALID;
}

enum registry_result registry_find(const uint8_t *tables, size_t length,
                                   size_t *value_offset, int *standard)
{
    if (length < VALUE_END || memcmp(tables, signature, sizeof signature) ||
        memcmp(tables + 12, signature, sizeof signature) ||
        tables[8] || tables[9] || tables[10] || tables[11] != 2)
        return invalid_record("registry: unsupported table header", 0);

    size_t key_position = 0;
    size_t pos = KEY_START;
    while (KEY_END - pos >= sizeof marker &&
           memcmp(tables + pos, marker, sizeof marker)) {
        const uint8_t *entry = tables + pos;
        unsigned len = be16(entry + 2);
        if (KEY_END - pos < KEY_HEADER + len + 1)
            return invalid_record("registry: key length at", pos);
        if (len == sizeof tv_key - 1 &&
            !memcmp(entry + KEY_HEADER, tv_key, len)) {
            if (key_position || entry[4] > 2 || entry[KEY_HEADER + len])
                return invalid_record("registry: ambiguous or malformed TV key at", pos);
            key_position = pos;
        }
        pos += KEY_HEADER + len + 1;
    }
    if (KEY_END - pos < sizeof marker)
        return invalid_record("registry: missing key table end at", pos);
    if (!key_position)
        return invalid_record("registry: exact TV key absent before", pos);

    size_t found = 0;
    pos = VALUE_START;
    while (VALUE_END - pos >= sizeof marker &&
           memcmp(tables + pos, marker, sizeof marker)) {
        const uint8_t *entry = tables + pos;
        if (VALUE_END - pos < VALUE_HEADER + 1)
            return invalid_record("registry: truncated value header at", pos);
        unsigned len = be16(entry + 6);
        if (VALUE_END - pos < VALUE_HEADER + len + 1)
            return invalid_record("registry: value length at", pos);

        if (be16(entry + 2) + KEY_START == key_position && be16(entry) != 0x7a) {
            const uint8_t *value = entry + VALUE_HEADER;
            if (be16(entry) || found || value[len])
                return invalid_record("registry: ambiguous or malformed TV value at", pos);
            if (entry[8] == 1 && len == 4 && !value[0] && !value[1] && !value[2])
                found = pos + VALUE_HEADER + 3;
            else if (entry[8] == 0 && len == 1)
                found = pos + VALUE_HEADER;
            else {
#ifdef __PPU__
                log_value("TV value type and length", (entry[8] << 16) | len);
#endif
                return invalid_record("registry: unsupported TV value at", pos);
            }
            if (tables[found] > 1)
                return invalid_record("registry: TV standard outside range at", found);
        }
        pos += VALUE_HEADER + len + 1;
    }
    if (VALUE_END - pos < sizeof marker)
        return invalid_record("registry: missing value table end at", pos);
    if (!found)
        return invalid_record("registry: no live TV value for key at", key_position);

    *value_offset = found;
    *standard = tables[found];
    return REGISTRY_OK;
}

#ifdef __PPU__
static int file_open(const char *path, int writable)
{
    s32 fd;
    int rc = sysLv2FsOpen(path, writable ? SYS_O_RDWR : SYS_O_RDONLY, &fd, 0, NULL, 0);
    if (rc) {
        log_value("registry open rc", rc);
        return -1;
    }
    return fd;
}

static int file_has_format_size(int fd)
{
    sysFSStat st;
    int rc = sysLv2FsFStat(fd, &st);
    if (rc) {
        log_value("registry stat rc", rc);
        return 0;
    }
    if (st.st_size != REGISTRY_SIZE || (st.st_mode & 0170000) != 0100000) {
        log_value("unexpected registry size", st.st_size);
        log_value("registry file mode", st.st_mode);
        return 0;
    }
    return 1;
}

static int64_t file_read(int fd, void *data, size_t size)
{
    u64 done;
    int rc = sysLv2FsRead(fd, data, size, &done);
    if (rc)
        log_value("registry read rc", rc);
    return rc ? -1 : (int64_t)done;
}

static int file_write_byte(int fd, size_t offset, uint8_t value)
{
    u64 position, done;
    return !sysLv2FsLSeek64(fd, offset, SEEK_SET, &position) &&
           position == offset &&
           !sysLv2FsWrite(fd, &value, 1, &done) && done == 1;
}

#define file_sync sysLv2FsFsync
#define file_close sysLv2FsClose
#else
static int file_open(const char *path, int writable)
{
    return open(path, writable ? O_RDWR : O_RDONLY);
}

static int file_has_format_size(int fd)
{
    struct stat st;
    return !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size == REGISTRY_SIZE;
}

static int64_t file_read(int fd, void *data, size_t size)
{
    ssize_t done;
    do {
        done = read(fd, data, size);
    } while (done < 0 && errno == EINTR);
    return done;
}

static int file_write_byte(int fd, size_t offset, uint8_t value)
{
    if (lseek(fd, (off_t)offset, SEEK_SET) != (off_t)offset)
        return 0;
    ssize_t done;
    do {
        done = write(fd, &value, 1);
    } while (done < 0 && errno == EINTR);
    return done == 1;
}

#define file_sync fsync
#define file_close close
#endif

static enum registry_result locate_on_disk(int fd, size_t *offset, int *standard)
{
    if (!file_has_format_size(fd))
        return REGISTRY_READ_ERROR;

    uint8_t *tables = malloc(VALUE_END);
    if (!tables)
        return REGISTRY_READ_ERROR;

    enum registry_result result = REGISTRY_READ_ERROR;
    size_t read_total = 0;
    while (read_total < VALUE_END) {
        int64_t count = file_read(fd, tables + read_total, VALUE_END - read_total);
        if (count <= 0)
            break;
        read_total += (size_t)count;
    }
    if (read_total == VALUE_END) {
#ifdef __PPU__
        static int first_parse = 1;
        if (first_parse) {
            log_value("registry parse begin, bytes", read_total);
            first_parse = 0;
        }
#endif
        result = registry_find(tables, read_total, offset, standard);
    }
    free(tables);
    return result;
}

static enum registry_result read_entry(const char *path, size_t *offset, int *standard)
{
    int fd = file_open(path, 0);
    if (fd < 0)
        return REGISTRY_READ_ERROR;
    enum registry_result result = locate_on_disk(fd, offset, standard);
    if (file_close(fd))
        return REGISTRY_READ_ERROR;
    return result;
}

enum registry_result registry_read(const char *path, int *standard)
{
    size_t offset;
    return read_entry(path, &offset, standard);
}

enum registry_result registry_apply(const char *path, int standard)
{
    if (standard != 0 && standard != 1)
        return REGISTRY_INVALID;

    size_t offset;
    int stored;
    enum registry_result result = read_entry(path, &offset, &stored);
    if (result != REGISTRY_OK)
        return result;
    if (stored == standard)
        return REGISTRY_UNCHANGED;

    int fd = file_open(path, 1);
    if (fd < 0)
        return REGISTRY_WRITE_ERROR;

    // Resolve the entry again on the descriptor that will receive the write.
    result = locate_on_disk(fd, &offset, &stored);
    if (result == REGISTRY_OK) {
        if (stored == standard)
            result = REGISTRY_UNCHANGED;
        else if (!file_write_byte(fd, offset, (uint8_t)standard) || file_sync(fd))
            result = REGISTRY_WRITE_ERROR;
    }
    if (file_close(fd))
        return REGISTRY_WRITE_ERROR;
    if (result != REGISTRY_OK)
        return result;

    size_t verified_offset;
    result = read_entry(path, &verified_offset, &stored);
    if (result != REGISTRY_OK || verified_offset != offset || stored != standard)
        return REGISTRY_VERIFY_ERROR;
    return REGISTRY_OK;
}
