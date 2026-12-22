/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host test for the ACPI table parser: firmware tables are built by hand in a fake physical-memory arena. */
#include <stdio.h>
#include <string.h>
#include "aurora.h"

static unsigned char mem[0x200000];                         /* fake physical memory, address 0 .. 2 MiB */
const unsigned char *acpi_phys(unsigned a) { return a < sizeof mem ? mem + a : mem; }
unsigned hal_ms(void) { return 0; }
void hal_serial_puts(const char *s) { (void)s; }

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void w32(unsigned a, unsigned v) { mem[a] = (unsigned char)v; mem[a + 1] = (unsigned char)(v >> 8); mem[a + 2] = (unsigned char)(v >> 16); mem[a + 3] = (unsigned char)(v >> 24); }
static void fixsum(unsigned a, unsigned len, unsigned cksum_off) { mem[a + cksum_off] = 0; unsigned char s = 0; for (unsigned i = 0; i < len; i++) s = (unsigned char)(s + mem[a + i]); mem[a + cksum_off] = (unsigned char)(0 - s); }

static void header(unsigned a, const char *sig, unsigned len) { memset(mem + a, 0, len); memcpy(mem + a, sig, 4); w32(a + 4, len); mem[a + 8] = 2; }

/* s5: bytes of the package body, s5len long */
static void build(int use_xsdt, const unsigned char *s5, int s5len, int reset, int break_dsdt_sum, int with_fadt)
{
    memset(mem, 0, sizeof mem);
    const unsigned RSDP = 0xE0010, RSDT = 0xE1000, FADT = 0xE2000, DSDT = 0xE3000, XSDT = 0xE4000;
    memcpy(mem + RSDP, "RSD PTR ", 8);
    mem[RSDP + 15] = use_xsdt ? 2 : 0;
    w32(RSDP + 16, RSDT); w32(RSDP + 24, XSDT);
    fixsum(RSDP, 20, 8);
    header(RSDT, "RSDT", 40); w32(RSDT + 36, with_fadt ? FADT : 0xE5000); fixsum(RSDT, 40, 9);
    header(XSDT, "XSDT", 44); w32(XSDT + 36, with_fadt ? FADT : 0xE5000); w32(XSDT + 40, 0); fixsum(XSDT, 44, 9);
    header(FADT, "FACP", 244);
    w32(FADT + 40, DSDT); w32(FADT + 48, 0xB2); mem[FADT + 52] = 0xA0; w32(FADT + 64, 0x1804); w32(FADT + 68, 0);
    if (reset) { w32(FADT + 112, 1u << 10); mem[FADT + 116] = 1; w32(FADT + 120, 0xCF9); mem[FADT + 128] = 0x06; }
    fixsum(FADT, 244, 9);
    unsigned n = 36;
    header(DSDT, "DSDT", 36 + 64);
    mem[DSDT + n++] = 0x10; mem[DSDT + n++] = 0x20;                          /* some unrelated AML first */
    mem[DSDT + n++] = 0x08; memcpy(mem + DSDT + n, "_S5_", 4); n += 4; mem[DSDT + n++] = 0x12;
    memcpy(mem + DSDT + n, s5, (size_t)s5len);
    fixsum(DSDT, 36 + 64, 9);
    if (break_dsdt_sum) mem[DSDT + 9] ^= 0x55;
}

int main(void)
{
    AcpiInfo a;
    static const unsigned char S5A[] = { 0x0A, 0x04, 0x0A, 0x05, 0x0A, 0x05, 0x0A, 0x00, 0x0A, 0x00 };   /* PkgLength 0x0A, 4 elements: 5, 5, 0, 0 (byte prefixes) */
    static const unsigned char S5B[] = { 0x06, 0x04, 0x00, 0x00, 0x00, 0x00 };                          /* ZeroOp encoding: SLP_TYPa = 0, SLP_TYPb = 0 */
    static const unsigned char S5C[] = { 0x06, 0x04, 0x01, 0x0A, 0x07, 0x00, 0x00 };                    /* OneOp for typa, prefixed typb */

    build(0, S5A, sizeof S5A, 1, 0, 1);                                                                 /* RSDT, byte prefixes, reset register */
    CHECK(acpi_scan(&a) == 1 && a.ok && a.pm1a == 0x1804 && a.typa == 5 && a.typb == 5);
    CHECK(a.smi_cmd == 0xB2 && a.acpi_enable == 0xA0);
    CHECK(a.have_reset && a.reset_space == 1 && a.reset_addr == 0xCF9 && a.reset_val == 0x06);

    build(1, S5A, sizeof S5A, 0, 0, 1);                                                                 /* XSDT path, no reset register */
    CHECK(acpi_scan(&a) == 1 && a.typa == 5 && !a.have_reset);

    build(0, S5B, sizeof S5B, 0, 0, 1);
    CHECK(acpi_scan(&a) == 1 && a.typa == 0 && a.typb == 0);                                            /* values 0/0 without BytePrefix */
    build(0, S5C, sizeof S5C, 0, 0, 1);
    CHECK(acpi_scan(&a) == 1 && a.typa == 1 && a.typb == 7);

    build(0, S5A, sizeof S5A, 0, 1, 1);
    CHECK(acpi_scan(&a) == 0);                                                                          /* corrupt DSDT checksum: refuse */
    build(0, S5A, sizeof S5A, 0, 0, 0);
    CHECK(acpi_scan(&a) == 0);                                                                          /* no FADT in the RSDT */
    memset(mem, 0, sizeof mem);
    CHECK(acpi_scan(&a) == 0);                                                                          /* no RSDP at all */

    /* the shutdown value written to PM1a_CNT: SLP_TYP in bits 10-12, SLP_EN bit 13 */
    build(0, S5A, sizeof S5A, 0, 0, 1);
    acpi_scan(&a);
    CHECK((unsigned)((a.typa << 10) | (1 << 13)) == 0x3400);

    printf(fails ? "acpi tests: %d FAILED\n" : "acpi tests: all passed\n", fails);
    return fails != 0;
}
