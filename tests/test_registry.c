#include "registry.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

enum { FILE_SIZE = 0x40000, KEY_START = 0x10, VALUE_START = 0x10000 };
static const char key_name[] = "/setting/display/tvSystem";
static const uint8_t end_marker[] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0, 0};
static uint8_t image[FILE_SIZE], reread[FILE_SIZE];

struct fixture {
    size_t key, value, value_end, key_end;
};

static void be16(uint8_t *p, size_t value)
{
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static size_t add_key(size_t pos, const char *name)
{
    size_t len = strlen(name);
    be16(image + pos, 0x317a);
    be16(image + pos + 2, len);
    image[pos + 4] = 0;
    memcpy(image + pos + 5, name, len + 1);
    return pos + 6 + len;
}

static size_t add_value(size_t pos, size_t key, uint8_t type,
                        const uint8_t *bytes, size_t len)
{
    be16(image + pos, 0);
    be16(image + pos + 2, key - KEY_START);
    be16(image + pos + 4, 0x413b);
    be16(image + pos + 6, len);
    image[pos + 8] = type;
    memcpy(image + pos + 9, bytes, len);
    image[pos + 9 + len] = 0;
    return pos + 10 + len;
}

static struct fixture make_fixture(int relocated, int value)
{
    const uint8_t header[] = {
        0xbc, 0xad, 0xad, 0xbc, 0, 0, 0, 0x90, 0, 0, 0, 2, 0xbc, 0xad, 0xad, 0xbc
    };
    memset(image, 0x5b, sizeof image);
    memcpy(image, header, sizeof header);

    size_t prefix_key = KEY_START;
    size_t target_key = add_key(prefix_key, "/setting/display/tvSystemShadow");
    if (relocated)
        target_key = add_key(target_key, "/setting/other/independent");
    size_t suffix_key = add_key(target_key, key_name);
    size_t key_end = add_key(suffix_key, "/other/setting/display/tvSystem");
    memcpy(image + key_end, end_marker, sizeof end_marker);
    add_key(key_end + sizeof end_marker, key_name);

    const uint8_t selected[] = {0, 0, 0, (uint8_t)value};
    // The marker inside a string must not terminate parsing.
    size_t position = add_value(VALUE_START, prefix_key, 2, end_marker, sizeof end_marker);
    if (relocated)
        position = add_value(position, suffix_key, 2, (const uint8_t *)key_name,
                             sizeof key_name);
    size_t target_value = position + 9;
    size_t value_end = add_value(position, target_key, 1, selected, sizeof selected);
    value_end = add_value(value_end, prefix_key, 1, selected, sizeof selected);
    memcpy(image + value_end, end_marker, sizeof end_marker);
    add_value(value_end + sizeof end_marker, target_key, 1, selected, sizeof selected);
    return (struct fixture){target_key, target_value, value_end, key_end};
}

static void save_fixture(const char *path, size_t len)
{
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    CHECK(fwrite(image, 1, len, f) == len);
    CHECK(!fclose(f));
}

static void check_bytes(const char *path, size_t changed_at, uint8_t expected)
{
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    CHECK(fread(reread, 1, sizeof reread, f) == sizeof reread);
    CHECK(fgetc(f) == EOF && !ferror(f));
    CHECK(!fclose(f));
    for (size_t i = 0; i < sizeof image; ++i)
        CHECK(reread[i] == (i == changed_at ? expected : image[i]));
}

static void test_file(const char *path, int value)
{
    struct fixture f = make_fixture(value, value);
    const int next = 1 - value;
    int actual = -1;
    save_fixture(path, sizeof image);
    CHECK(registry_read(path, &actual) == REGISTRY_OK && actual == value);
    CHECK(registry_apply(path, next) == REGISTRY_OK);
    CHECK(registry_read(path, &actual) == REGISTRY_OK && actual == next);
    check_bytes(path, f.value + 3, (uint8_t)next);

    struct timespec times[2] = {{1000000000, 0}, {1000000000, 0}};
    struct stat st;
    CHECK(!utimensat(AT_FDCWD, path, times, 0));
    CHECK(registry_apply(path, next) == REGISTRY_UNCHANGED);
    CHECK(!stat(path, &st) && st.st_mtim.tv_sec == times[1].tv_sec);
    check_bytes(path, f.value + 3, (uint8_t)next);

    if (geteuid() != 0) {
        CHECK(!chmod(path, 0400));
        CHECK(registry_apply(path, next) == REGISTRY_UNCHANGED);
        CHECK(registry_apply(path, value) == REGISTRY_WRITE_ERROR);
        check_bytes(path, f.value + 3, (uint8_t)next);
        CHECK(!chmod(path, 0600));
    }

    CHECK(registry_apply(path, value) == REGISTRY_OK);
    check_bytes(path, FILE_SIZE, 0);
}

static void expect_invalid(void)
{
    int standard = -1;
    size_t offset = 0;
    CHECK(registry_find(image, sizeof image, &offset, &standard) == REGISTRY_INVALID);
    CHECK(standard == -1 && offset == 0);
}

int main(void)
{
    char path[] = "/tmp/phosphor-xregistry-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    CHECK(!close(fd));
    test_file(path, 0);
    test_file(path, 1);

    struct fixture f = make_fixture(1, 0);
    size_t offset;
    int standard;
    CHECK(registry_find(image, 0x1ffff, &offset, &standard) == REGISTRY_INVALID);
    image[0] = 0;
    expect_invalid();
    f = make_fixture(1, 0);
    image[11] = 3;
    expect_invalid();
    f = make_fixture(1, 0);
    image[f.key + 5] = '!';
    expect_invalid();
    f = make_fixture(1, 0);
    image[f.key + 4] = 3;
    expect_invalid();
    f = make_fixture(1, 0);
    image[f.key + 5 + sizeof key_name - 1] = 0xff;
    expect_invalid();
    f = make_fixture(1, 0);
    memcpy(image + add_key(f.key_end, key_name), end_marker, sizeof end_marker);
    expect_invalid();
    f = make_fixture(1, 0);
    be16(image + f.value - 7, 0xffff);
    expect_invalid();
    f = make_fixture(1, 0);
    image[f.value - 1] = 2;
    expect_invalid();
    f = make_fixture(1, 0);
    be16(image + f.value - 3, 0xffff);
    expect_invalid();
    f = make_fixture(1, 0);
    image[f.value + 4] = 1;
    expect_invalid();
    f = make_fixture(1, 0);
    image[f.value] = 1;
    expect_invalid();
    f = make_fixture(1, 0);
    image[f.value + 3] = 2;
    expect_invalid();
    save_fixture(path, sizeof image);
    CHECK(registry_apply(path, 1) == REGISTRY_INVALID);
    check_bytes(path, FILE_SIZE, 0);
    f = make_fixture(1, 0);
    const uint8_t duplicate[] = {0, 0, 0, 1};
    size_t end = add_value(f.value_end, f.key, 1, duplicate, sizeof duplicate);
    memcpy(image + end, end_marker, sizeof end_marker);
    expect_invalid();

    // A nonzero separator on an unrelated value and a deleted reference
    // must not hide the live TV entry.
    f = make_fixture(0, 0);
    image[f.value - 10] = 0xff;
    end = add_value(f.value_end, f.key, 1, duplicate, sizeof duplicate);
    be16(image + f.value_end, 0x7a);
    memcpy(image + end, end_marker, sizeof end_marker);
    save_fixture(path, sizeof image);
    CHECK(registry_apply(path, 1) == REGISTRY_OK);
    check_bytes(path, f.value + 3, 1);

    // Check the one-byte boolean representation independently of the integer.
    f = make_fixture(0, 0);
    end = add_value(f.value - 9, f.key, 0, duplicate, 1);
    memcpy(image + end, end_marker, sizeof end_marker);
    save_fixture(path, sizeof image);
    CHECK(registry_apply(path, 1) == REGISTRY_OK);
    check_bytes(path, f.value, 1);

    make_fixture(0, 0);
    save_fixture(path, FILE_SIZE - 1);
    CHECK(registry_read(path, &standard) == REGISTRY_READ_ERROR);
    CHECK(registry_apply(path, 1) == REGISTRY_READ_ERROR);
    CHECK(!unlink(path));
    CHECK(registry_read(path, &standard) == REGISTRY_READ_ERROR);
    CHECK(registry_apply(path, 1) == REGISTRY_READ_ERROR);
    puts("Registry tests passed (both directions, only one byte changed, read-only/no-op, invalid data).");
    return 0;
}
