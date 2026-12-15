/*
 * universal_crc - CRC code generator for C99 and Rust
 *
 * Copyright (C) 2011-2026 Danjel McGougan <danjel@mcgougan.se>
 *
 * Ideas and inspiration from at least these sources:
 *
 *   A PAINLESS GUIDE TO CRC ERROR DETECTION ALGORITHMS by Ross N. Williams
 *   (http://www.ross.net/crc/crcpaper.html)
 *
 *   PYCRC by Thomas Pircher
 *   (https://pycrc.org)
 *
 *   Everything we know about CRC but afraid to forget, by Andrew Kadatch and
 *   Bob Jenkins (2010): the interleaved algorithm is their interleaved
 *   word-by-word CRC, section 4.11
 *
 *   Fast CRC Computation for Generic Polynomials Using PCLMULQDQ
 *   Instruction, by Vinodh Gopal et al. (Intel, 2009): the clmul algorithm
 *
 *   Two-stage CRC reduction by R. J. Glaise (1997) and sparse multiples
 *   in Chorba by Sam Russell (2024): the xor-fold algorithm
 *
 * The built-in models come from the Catalogue of parametrised CRC
 * algorithms by Greg Cook (https://reveng.sourceforge.io/crc-catalogue/),
 * all those up to 64 bits.
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * The code that this program generates is not covered by the GPL: it is
 * free to use, copy, modify and distribute for any purpose, without
 * conditions. See the notice in the generated code.
 */

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VERSION "2.3"
#define AUTHOR "Danjel McGougan"
#define CONTACT AUTHOR " <danjel@mcgougan.se>"

typedef uint64_t reg_t;

/*
 * CRC model, using the parameters of the Rocksoft model as in the CRC
 * catalogue. The polynomial and init are in normal (non-reflected) form.
 */
struct model {
    unsigned int width;
    reg_t poly;
    reg_t init;
    bool refin;
    bool refout;
    reg_t xorout;
};

struct catalogue_entry {
    const char *name;
    const char *aliases;    /* comma-separated */
    unsigned int width;
    reg_t poly;
    reg_t init;
    bool refin;
    bool refout;
    reg_t xorout;
    reg_t check;
    reg_t residue;
};

static const struct catalogue_entry catalogue[] = {
    { "CRC-3/GSM", "", 3, 0x3, 0x0, false, false, 0x7, 0x4, 0x2 },
    { "CRC-3/ROHC", "", 3, 0x3, 0x7, true, true, 0x0, 0x6, 0x0 },
    { "CRC-4/G-704", "CRC-4/ITU", 4, 0x3, 0x0, true, true, 0x0, 0x7, 0x0 },
    { "CRC-4/INTERLAKEN", "", 4, 0x3, 0xf, false, false, 0xf, 0xb, 0x2 },
    { "CRC-5/EPC-C1G2", "CRC-5/EPC", 5, 0x09, 0x09, false, false, 0x00, 0x00, 0x00 },
    { "CRC-5/G-704", "CRC-5/ITU", 5, 0x15, 0x00, true, true, 0x00, 0x07, 0x00 },
    { "CRC-5/USB", "", 5, 0x05, 0x1f, true, true, 0x1f, 0x19, 0x06 },
    { "CRC-6/CDMA2000-A", "", 6, 0x27, 0x3f, false, false, 0x00, 0x0d, 0x00 },
    { "CRC-6/CDMA2000-B", "", 6, 0x07, 0x3f, false, false, 0x00, 0x3b, 0x00 },
    { "CRC-6/DARC", "", 6, 0x19, 0x00, true, true, 0x00, 0x26, 0x00 },
    { "CRC-6/G-704", "CRC-6/ITU", 6, 0x03, 0x00, true, true, 0x00, 0x06, 0x00 },
    { "CRC-6/GSM", "", 6, 0x2f, 0x00, false, false, 0x3f, 0x13, 0x3a },
    { "CRC-7/MMC", "CRC-7", 7, 0x09, 0x00, false, false, 0x00, 0x75, 0x00 },
    { "CRC-7/ROHC", "", 7, 0x4f, 0x7f, true, true, 0x00, 0x53, 0x00 },
    { "CRC-7/UMTS", "", 7, 0x45, 0x00, false, false, 0x00, 0x61, 0x00 },
    { "CRC-8/AUTOSAR", "", 8, 0x2f, 0xff, false, false, 0xff, 0xdf, 0x42 },
    { "CRC-8/BLUETOOTH", "", 8, 0xa7, 0x00, true, true, 0x00, 0x26, 0x00 },
    { "CRC-8/CDMA2000", "", 8, 0x9b, 0xff, false, false, 0x00, 0xda, 0x00 },
    { "CRC-8/DARC", "", 8, 0x39, 0x00, true, true, 0x00, 0x15, 0x00 },
    { "CRC-8/DVB-S2", "", 8, 0xd5, 0x00, false, false, 0x00, 0xbc, 0x00 },
    { "CRC-8/GSM-A", "", 8, 0x1d, 0x00, false, false, 0x00, 0x37, 0x00 },
    { "CRC-8/GSM-B", "", 8, 0x49, 0x00, false, false, 0xff, 0x94, 0x53 },
    { "CRC-8/HITAG", "", 8, 0x1d, 0xff, false, false, 0x00, 0xb4, 0x00 },
    { "CRC-8/I-432-1", "CRC-8/ITU", 8, 0x07, 0x00, false, false, 0x55, 0xa1, 0xac },
    { "CRC-8/I-CODE", "", 8, 0x1d, 0xfd, false, false, 0x00, 0x7e, 0x00 },
    { "CRC-8/LTE", "", 8, 0x9b, 0x00, false, false, 0x00, 0xea, 0x00 },
    { "CRC-8/MAXIM-DOW", "CRC-8/MAXIM,DOW-CRC", 8, 0x31, 0x00, true, true, 0x00, 0xa1, 0x00 },
    { "CRC-8/MIFARE-MAD", "", 8, 0x1d, 0xc7, false, false, 0x00, 0x99, 0x00 },
    { "CRC-8/NRSC-5", "", 8, 0x31, 0xff, false, false, 0x00, 0xf7, 0x00 },
    { "CRC-8/OPENSAFETY", "", 8, 0x2f, 0x00, false, false, 0x00, 0x3e, 0x00 },
    { "CRC-8/ROHC", "", 8, 0x07, 0xff, true, true, 0x00, 0xd0, 0x00 },
    { "CRC-8/SAE-J1850", "", 8, 0x1d, 0xff, false, false, 0xff, 0x4b, 0xc4 },
    { "CRC-8/SMBUS", "CRC-8", 8, 0x07, 0x00, false, false, 0x00, 0xf4, 0x00 },
    { "CRC-8/TECH-3250", "CRC-8/AES,CRC-8/EBU", 8, 0x1d, 0xff, true, true, 0x00, 0x97, 0x00 },
    { "CRC-8/WCDMA", "", 8, 0x9b, 0x00, true, true, 0x00, 0x25, 0x00 },
    { "CRC-10/ATM", "CRC-10,CRC-10/I-610", 10, 0x233, 0x000, false, false, 0x000, 0x199, 0x000 },
    { "CRC-10/CDMA2000", "", 10, 0x3d9, 0x3ff, false, false, 0x000, 0x233, 0x000 },
    { "CRC-10/GSM", "", 10, 0x175, 0x000, false, false, 0x3ff, 0x12a, 0x0c6 },
    { "CRC-11/FLEXRAY", "CRC-11", 11, 0x385, 0x01a, false, false, 0x000, 0x5a3, 0x000 },
    { "CRC-11/UMTS", "", 11, 0x307, 0x000, false, false, 0x000, 0x061, 0x000 },
    { "CRC-12/CDMA2000", "", 12, 0xf13, 0xfff, false, false, 0x000, 0xd4d, 0x000 },
    { "CRC-12/DECT", "X-CRC-12", 12, 0x80f, 0x000, false, false, 0x000, 0xf5b, 0x000 },
    { "CRC-12/GSM", "", 12, 0xd31, 0x000, false, false, 0xfff, 0xb34, 0x178 },
    { "CRC-12/UMTS", "CRC-12/3GPP", 12, 0x80f, 0x000, false, true, 0x000, 0xdaf, 0x000 },
    { "CRC-13/BBC", "", 13, 0x1cf5, 0x0000, false, false, 0x0000, 0x04fa, 0x0000 },
    { "CRC-14/DARC", "", 14, 0x0805, 0x0000, true, true, 0x0000, 0x082d, 0x0000 },
    { "CRC-14/GSM", "", 14, 0x202d, 0x0000, false, false, 0x3fff, 0x30ae, 0x031e },
    { "CRC-15/CAN", "CRC-15", 15, 0x4599, 0x0000, false, false, 0x0000, 0x059e, 0x0000 },
    { "CRC-15/MPT1327", "", 15, 0x6815, 0x0000, false, false, 0x0001, 0x2566, 0x6815 },
    { "CRC-16/ARC", "ARC,CRC-16,CRC-16/LHA,CRC-IBM", 16, 0x8005, 0x0000, true, true, 0x0000, 0xbb3d, 0x0000 },
    { "CRC-16/CDMA2000", "", 16, 0xc867, 0xffff, false, false, 0x0000, 0x4c06, 0x0000 },
    { "CRC-16/CMS", "", 16, 0x8005, 0xffff, false, false, 0x0000, 0xaee7, 0x0000 },
    { "CRC-16/DDS-110", "", 16, 0x8005, 0x800d, false, false, 0x0000, 0x9ecf, 0x0000 },
    { "CRC-16/DECT-R", "R-CRC-16", 16, 0x0589, 0x0000, false, false, 0x0001, 0x007e, 0x0589 },
    { "CRC-16/DECT-X", "X-CRC-16", 16, 0x0589, 0x0000, false, false, 0x0000, 0x007f, 0x0000 },
    { "CRC-16/DNP", "", 16, 0x3d65, 0x0000, true, true, 0xffff, 0xea82, 0x66c5 },
    { "CRC-16/EN-13757", "", 16, 0x3d65, 0x0000, false, false, 0xffff, 0xc2b7, 0xa366 },
    { "CRC-16/GENIBUS", "CRC-16/DARC,CRC-16/EPC,CRC-16/EPC-C1G2,CRC-16/I-CODE", 16, 0x1021, 0xffff, false, false, 0xffff, 0xd64e, 0x1d0f },
    { "CRC-16/GSM", "", 16, 0x1021, 0x0000, false, false, 0xffff, 0xce3c, 0x1d0f },
    { "CRC-16/IBM-3740", "CRC-16/AUTOSAR,CRC-16/CCITT-false", 16, 0x1021, 0xffff, false, false, 0x0000, 0x29b1, 0x0000 },
    { "CRC-16/IBM-SDLC", "CRC-16/ISO-HDLC,CRC-16/ISO-IEC-14443-3-B,CRC-16/X-25,CRC-B,X-25", 16, 0x1021, 0xffff, true, true, 0xffff, 0x906e, 0xf0b8 },
    { "CRC-16/ISO-IEC-14443-3-A", "CRC-A", 16, 0x1021, 0xc6c6, true, true, 0x0000, 0xbf05, 0x0000 },
    { "CRC-16/KERMIT", "CRC-16/BLUETOOTH,CRC-16/CCITT,CRC-16/CCITT-true,CRC-16/V-41-LSB,CRC-CCITT,KERMIT", 16, 0x1021, 0x0000, true, true, 0x0000, 0x2189, 0x0000 },
    { "CRC-16/LJ1200", "", 16, 0x6f63, 0x0000, false, false, 0x0000, 0xbdf4, 0x0000 },
    { "CRC-16/M17", "", 16, 0x5935, 0xffff, false, false, 0x0000, 0x772b, 0x0000 },
    { "CRC-16/MAXIM-DOW", "CRC-16/MAXIM", 16, 0x8005, 0x0000, true, true, 0xffff, 0x44c2, 0xb001 },
    { "CRC-16/MCRF4XX", "", 16, 0x1021, 0xffff, true, true, 0x0000, 0x6f91, 0x0000 },
    { "CRC-16/MODBUS", "MODBUS", 16, 0x8005, 0xffff, true, true, 0x0000, 0x4b37, 0x0000 },
    { "CRC-16/NRSC-5", "", 16, 0x080b, 0xffff, true, true, 0x0000, 0xa066, 0x0000 },
    { "CRC-16/OPENSAFETY-A", "", 16, 0x5935, 0x0000, false, false, 0x0000, 0x5d38, 0x0000 },
    { "CRC-16/OPENSAFETY-B", "", 16, 0x755b, 0x0000, false, false, 0x0000, 0x20fe, 0x0000 },
    { "CRC-16/PROFIBUS", "CRC-16/IEC-61158-2", 16, 0x1dcf, 0xffff, false, false, 0xffff, 0xa819, 0xe394 },
    { "CRC-16/RIELLO", "", 16, 0x1021, 0xb2aa, true, true, 0x0000, 0x63d0, 0x0000 },
    { "CRC-16/SPI-FUJITSU", "CRC-16/AUG-CCITT", 16, 0x1021, 0x1d0f, false, false, 0x0000, 0xe5cc, 0x0000 },
    { "CRC-16/T10-DIF", "", 16, 0x8bb7, 0x0000, false, false, 0x0000, 0xd0db, 0x0000 },
    { "CRC-16/TELEDISK", "", 16, 0xa097, 0x0000, false, false, 0x0000, 0x0fb3, 0x0000 },
    { "CRC-16/TMS37157", "", 16, 0x1021, 0x89ec, true, true, 0x0000, 0x26b1, 0x0000 },
    { "CRC-16/UMTS", "CRC-16/BUYPASS,CRC-16/VERIFONE", 16, 0x8005, 0x0000, false, false, 0x0000, 0xfee8, 0x0000 },
    { "CRC-16/USB", "", 16, 0x8005, 0xffff, true, true, 0xffff, 0xb4c8, 0xb001 },
    { "CRC-16/XMODEM", "CRC-16/ACORN,CRC-16/LTE,CRC-16/V-41-MSB,XMODEM,ZMODEM", 16, 0x1021, 0x0000, false, false, 0x0000, 0x31c3, 0x0000 },
    { "CRC-17/CAN-FD", "", 17, 0x1685b, 0x00000, false, false, 0x00000, 0x04f03, 0x00000 },
    { "CRC-21/CAN-FD", "", 21, 0x102899, 0x000000, false, false, 0x000000, 0x0ed841, 0x000000 },
    { "CRC-24/BLE", "", 24, 0x00065b, 0x555555, true, true, 0x000000, 0xc25a56, 0x000000 },
    { "CRC-24/FLEXRAY-A", "", 24, 0x5d6dcb, 0xfedcba, false, false, 0x000000, 0x7979bd, 0x000000 },
    { "CRC-24/FLEXRAY-B", "", 24, 0x5d6dcb, 0xabcdef, false, false, 0x000000, 0x1f23b8, 0x000000 },
    { "CRC-24/INTERLAKEN", "", 24, 0x328b63, 0xffffff, false, false, 0xffffff, 0xb4f3e6, 0x144e63 },
    { "CRC-24/LTE-A", "", 24, 0x864cfb, 0x000000, false, false, 0x000000, 0xcde703, 0x000000 },
    { "CRC-24/LTE-B", "", 24, 0x800063, 0x000000, false, false, 0x000000, 0x23ef52, 0x000000 },
    { "CRC-24/OPENPGP", "CRC-24", 24, 0x864cfb, 0xb704ce, false, false, 0x000000, 0x21cf02, 0x000000 },
    { "CRC-24/OS-9", "", 24, 0x800063, 0xffffff, false, false, 0xffffff, 0x200fa5, 0x800fe3 },
    { "CRC-30/CDMA", "", 30, 0x2030b9c7, 0x3fffffff, false, false, 0x3fffffff, 0x04c34abf, 0x34efa55a },
    { "CRC-31/PHILIPS", "", 31, 0x04c11db7, 0x7fffffff, false, false, 0x7fffffff, 0x0ce9e46c, 0x4eaf26f1 },
    { "CRC-32/AIXM", "CRC-32Q", 32, 0x814141ab, 0x00000000, false, false, 0x00000000, 0x3010bf7f, 0x00000000 },
    { "CRC-32/AUTOSAR", "", 32, 0xf4acfb13, 0xffffffff, true, true, 0xffffffff, 0x1697d06a, 0x904cddbf },
    { "CRC-32/BASE91-D", "CRC-32D", 32, 0xa833982b, 0xffffffff, true, true, 0xffffffff, 0x87315576, 0x45270551 },
    { "CRC-32/BZIP2", "CRC-32/AAL5,CRC-32/DECT-B,B-CRC-32", 32, 0x04c11db7, 0xffffffff, false, false, 0xffffffff, 0xfc891918, 0xc704dd7b },
    { "CRC-32/CD-ROM-EDC", "", 32, 0x8001801b, 0x00000000, true, true, 0x00000000, 0x6ec2edc4, 0x00000000 },
    { "CRC-32/CKSUM", "CKSUM,CRC-32/POSIX", 32, 0x04c11db7, 0x00000000, false, false, 0xffffffff, 0x765e7680, 0xc704dd7b },
    { "CRC-32/ISCSI", "CRC-32/BASE91-C,CRC-32/CASTAGNOLI,CRC-32/INTERLAKEN,CRC-32C,CRC-32/NVME", 32, 0x1edc6f41, 0xffffffff, true, true, 0xffffffff, 0xe3069283, 0xb798b438 },
    { "CRC-32/ISO-HDLC", "CRC-32,CRC-32/ADCCP,CRC-32/V-42,CRC-32/XZ,PKZIP", 32, 0x04c11db7, 0xffffffff, true, true, 0xffffffff, 0xcbf43926, 0xdebb20e3 },
    { "CRC-32/JAMCRC", "JAMCRC", 32, 0x04c11db7, 0xffffffff, true, true, 0x00000000, 0x340bc6d9, 0x00000000 },
    { "CRC-32/MEF", "", 32, 0x741b8cd7, 0xffffffff, true, true, 0x00000000, 0xd2c22f51, 0x00000000 },
    { "CRC-32/MPEG-2", "", 32, 0x04c11db7, 0xffffffff, false, false, 0x00000000, 0x0376e6e7, 0x00000000 },
    { "CRC-32/XFER", "XFER", 32, 0x000000af, 0x00000000, false, false, 0x00000000, 0xbd0be338, 0x00000000 },
    { "CRC-40/GSM", "", 40, 0x0004820009, 0x0000000000, false, false, 0xffffffffff, 0xd4164fc646, 0xc4ff8071ff },
    { "CRC-64/ECMA-182", "CRC-64", 64, 0x42f0e1eba9ea3693, 0x0000000000000000, false, false, 0x0000000000000000, 0x6c40df5f0b497347, 0x0000000000000000 },
    { "CRC-64/GO-ISO", "", 64, 0x000000000000001b, 0xffffffffffffffff, true, true, 0xffffffffffffffff, 0xb90956c775a41001, 0x5300000000000000 },
    { "CRC-64/MS", "", 64, 0x259c84cba6426349, 0xffffffffffffffff, true, true, 0x0000000000000000, 0x75d4b74f024eceea, 0x0000000000000000 },
    { "CRC-64/NVME", "", 64, 0xad93d23594c93659, 0xffffffffffffffff, true, true, 0xffffffffffffffff, 0xae8b14860a799888, 0xf310303b2b6f6e42 },
    { "CRC-64/REDIS", "", 64, 0xad93d23594c935a9, 0x0000000000000000, true, true, 0x0000000000000000, 0xe9c6d914c4b8d9ca, 0x0000000000000000 },
    { "CRC-64/WE", "", 64, 0x42f0e1eba9ea3693, 0xffffffffffffffff, false, false, 0xffffffffffffffff, 0x62ec59e3f1a4f00a, 0xfcacbebd5931a992 },
    { "CRC-64/XZ", "CRC-64/GO-ECMA", 64, 0x42f0e1eba9ea3693, 0xffffffffffffffff, true, true, 0xffffffffffffffff, 0x995dc9bbdf1939fa, 0x49958c9abd7d353f },
};

#define CATALOGUE_SIZE (sizeof(catalogue) / sizeof(catalogue[0]))

/*
 * Reference CRC implementation, slow but simple; used to generate tables
 * and test vectors
 */

static reg_t width_mask(unsigned int width)
{
    return width >= 64 ? ~(reg_t)0 : ((reg_t)1 << width) - 1;
}

static reg_t reflect(reg_t value, unsigned int bits)
{
    reg_t result = 0;
    unsigned int i;

    for (i = 0; i < bits; i++) {
        result = (result << 1) | (value & 1);
        value >>= 1;
    }
    return result;
}

/*
 * Feed the low nbits of value, most significant first, into a normal
 * register; bits above the 64 of value are zero
 */
static reg_t feed_bits(const struct model *m, reg_t reg, reg_t value, unsigned int nbits)
{
    reg_t top = (reg_t)1 << (m->width - 1);
    reg_t mask = width_mask(m->width);

    while (nbits > 0) {
        bool in = --nbits < 64 && ((value >> nbits) & 1);
        bool out = (reg & top) != 0;
        reg = (reg << 1) & mask;
        if (in != out) {
            reg ^= m->poly;
        }
    }
    return reg;
}

static reg_t crc_reference(const struct model *m, const uint8_t *data, size_t len)
{
    reg_t reg = m->init;
    size_t i;

    for (i = 0; i < len; i++) {
        reg = feed_bits(m, reg, m->refin ? reflect(data[i], 8) : data[i], 8);
    }
    if (m->refout) {
        reg = reflect(reg, m->width);
    }
    return reg ^ m->xorout;
}

static reg_t crc_check(const struct model *m)
{
    return crc_reference(m, (const uint8_t *)"123456789", 9);
}

/*
 * The residue as defined in the CRC catalogue: the register after reading
 * a codeword without errors, reflected if refout, without the final XOR
 */
static reg_t crc_residue(const struct model *m)
{
    reg_t reg = m->refout ? reflect(m->xorout, m->width) : m->xorout;

    reg = feed_bits(m, reg, 0, m->width);
    return m->refout ? reflect(reg, m->width) : reg;
}

static int compare_nocase(const char *a, const char *b, size_t n)
{
    for (; n > 0; a++, b++, n--) {
        int d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
        if (d || !*a) {
            return d;
        }
    }
    return 0;
}

static const struct catalogue_entry *find_model(const char *name)
{
    size_t i;

    for (i = 0; i < CATALOGUE_SIZE; i++) {
        const char *a = catalogue[i].aliases;
        size_t len = strlen(name);

        if (strlen(catalogue[i].name) == len &&
            compare_nocase(catalogue[i].name, name, len) == 0) {
            return &catalogue[i];
        }
        while (*a) {
            const char *end = strchr(a, ',');
            size_t alen = end ? (size_t)(end - a) : strlen(a);
            if (alen == len && compare_nocase(a, name, len) == 0) {
                return &catalogue[i];
            }
            a += alen;
            if (*a == ',') {
                a++;
            }
        }
    }
    return NULL;
}

static const struct catalogue_entry *match_model(const struct model *m)
{
    size_t i;

    for (i = 0; i < CATALOGUE_SIZE; i++) {
        const struct catalogue_entry *e = &catalogue[i];
        if (e->width == m->width && e->poly == m->poly && e->init == m->init &&
            e->refin == m->refin && e->refout == m->refout && e->xorout == m->xorout) {
            return e;
        }
    }
    return NULL;
}

static struct model entry_model(const struct catalogue_entry *e)
{
    struct model m;

    m.width = e->width;
    m.poly = e->poly;
    m.init = e->init;
    m.refin = e->refin;
    m.refout = e->refout;
    m.xorout = e->xorout;
    return m;
}

/*
 * Code generation
 */

static void fail(const char *fmt, ...);

enum algo {
    ALGO_BITWISE,
    ALGO_NIBBLE,
    ALGO_NIBBLE2,
    ALGO_BYTE,
    ALGO_WORD,
    ALGO_INTERLEAVED,
    ALGO_CLMUL,
    ALGO_XOR_FOLD
};

static const struct {
    const char *name;
    enum algo algo;
    const char *description;
} algorithms[] = {
    { "bitwise", ALGO_BITWISE, "1 bit at a time, no table" },
    { "nibble", ALGO_NIBBLE, "4 bits at a time, 16-entry table" },
    { "nibble2", ALGO_NIBBLE2, "8 bits at a time, two lookups in a 32-entry table" },
    { "byte", ALGO_BYTE, "8 bits at a time, 256-entry table" },
    { "word", ALGO_WORD, "32 bits at a time, four lookups in a 1024-entry table" },
    { "interleaved", ALGO_INTERLEAVED,
      "64 bits at a time, several CRCs at once, 4096-entry table" },
    { "clmul", ALGO_CLMUL,
      "carry-less multiplication on x86-64 and ARM64, else interleaved" },
    { "xor-fold", ALGO_XOR_FOLD,
      "AVX2 XOR folding for selected polynomials, else clmul" },
};

#define ALGORITHM_COUNT (sizeof(algorithms) / sizeof(algorithms[0]))

/* CRCs calculated at once by the interleaved algorithm, unless --interleave */
#define DEFAULT_INTERLEAVE 4

enum fold_kind { FOLD_NONE, FOLD_PERIOD, FOLD_SPARSE, FOLD_MIXED };

struct fold_plan {
    enum fold_kind kind;
    unsigned int cutoff;    /* bytes */
    unsigned int period;    /* bytes, after scaling to at least four vectors */
    unsigned int count;     /* number of exponents including 0 */
    unsigned int taps[12];  /* descending, in 32-byte blocks for sparse, bytes for mixed */
    unsigned int lanes;     /* CLMUL lanes for mixed */
    unsigned int vectors;   /* XOR vectors per step for mixed */
};

struct gen {
    struct model m;
    enum algo algo;
    const char *name;           /* prefix of identifiers and file names */
    char upper[64];             /* name in upper case, for macros */
    char table[64];             /* name of the table */
    const char *crc_type;       /* generated register type */
    const char *tab_type;       /* generated table entry type */
    bool custom_type;           /* crc_type is user-defined, may be wider */
    bool custom_table;          /* tab_type is user-defined, may be wider */
    unsigned int tbits;         /* bits in the natural CRC type: 8, 16, 32 or 64 */
    unsigned int shift;         /* tbits - width */
    bool narrow;                /* expressions need a cast back to crc_type */
    reg_t tmask;                /* mask of tbits bits */
    unsigned int interleave;    /* CRCs calculated at once by interleaved */
    struct fold_plan fold;
    bool test;
    bool rust;
    bool stdout_mode;           /* all files concatenated on stdout */
    const char *command;        /* canonical command line */
};

static bool uses_clmul(const struct gen *g)
{
    return g->algo == ALGO_CLMUL || g->algo == ALGO_XOR_FOLD;
}

/*
 * How the generated code holds the CRC register
 *
 * The register is kept in the smallest of uint8_t, uint16_t, uint32_t and
 * uint64_t that has room for it: tbits bits. With refin, it is reflected,
 * kept in the low width bits and shifted right. Without refin, it is kept in
 * the top width bits (the low shift bits are zero) and shifted left. Either
 * way, the message bytes are XORed in at the end that is shifted out first,
 * and every table lookup is indexed by a whole byte or nibble.
 *
 * Type rules:
 * - Expressions on uint8_t and uint16_t are promoted to int, so they are cast
 *   back to the CRC type (narrow; cast()).
 * - A CRC type given with --crc-type may be wider than tbits bits, so left
 *   shifts are masked to tbits bits (custom_type; crc_shl()).
 * - A table type given with --table-type may be wider and unsigned, so left
 *   shifts of uint8_t and uint16_t registers are done in uint32_t to keep the
 *   whole expression unsigned (custom_table; crc_shl()).
 */

/* The code generator being run, for the placeholders */
static const struct gen *current;

/*
 * Returns a copy of fmt, to free, with these placeholders replaced:
 *   ${name}        prefix of the identifiers, such as crc
 *   ${NAME}        the prefix in upper case, for macros
 *   ${type}        generated register type
 *   ${table}       name of the table
 *   ${table_type}  table entry type for C
 */
static char *expand(const char *fmt)
{
    static const char *keys[] = { "${name}", "${NAME}", "${type}", "${table}", "${table_type}" };
    size_t size = strlen(fmt) + 1, len = 0;
    char *result = malloc(size);
    const char *p = fmt;

    while (result && *p) {
        const char *value = NULL;
        size_t skip = 1, vlen;

        if (p[0] == '$' && p[1] == '{') {
            const char *values[] = {
                current->name, current->upper, current->crc_type, current->table,
                current->tab_type
            };
            size_t k = 0;

            while (k < 5 && strncmp(p, keys[k], strlen(keys[k]))) {
                k++;
            }
            if (k == 5) {
                fail("internal error: unknown placeholder in \"%s\"", fmt);
            }
            value = values[k];
            skip = strlen(keys[k]);
        }
        vlen = value ? strlen(value) : 1;
        if (len + vlen + 1 > size) {
            size = 2 * (len + vlen + 1);
            result = realloc(result, size);
            if (!result) {
                break;
            }
        }
        memcpy(result + len, value ? value : p, vlen);
        len += vlen;
        p += skip;
    }
    if (!result) {
        fail("out of memory");
    }
    result[len] = 0;
    return result;
}

/*
 * Strings for building expressions. They are kept until free_strings(), so
 * they can be combined freely.
 */
struct string {
    struct string *next;
    char s[];
};

static struct string *strings;

/* vsprintf to a new string, with the placeholders of expand() */
static const char *vstr(const char *fmt, va_list ap)
{
    char *f = expand(fmt);
    struct string *s;
    va_list ap2;
    int len;

    va_copy(ap2, ap);
    len = vsnprintf(NULL, 0, f, ap2);
    va_end(ap2);
    s = len < 0 ? NULL : malloc(sizeof(*s) + (size_t)len + 1);
    if (!s) {
        fail("out of memory");
        free(f);
        return "";
    }
    vsnprintf(s->s, (size_t)len + 1, f, ap);
    free(f);
    s->next = strings;
    strings = s;
    return s->s;
}

/* sprintf to a new string, with the placeholders of expand() */
static const char *str(const char *fmt, ...)
{
    const char *s;
    va_list ap;

    va_start(ap, fmt);
    s = vstr(fmt, ap);
    va_end(ap);
    return s;
}

static void free_strings(void)
{
    while (strings) {
        struct string *next = strings->next;
        free(strings);
        strings = next;
    }
}

/*
 * Output of generated code, indented by the braces that are open: a line
 * that ends with { opens a block, and one that starts with } closes it.
 * Tabs at the start of a line add to the indentation, for continued lines.
 * Rust array literals also open blocks. C preprocessor lines and the inside
 * of extern "C" { } are not indented.
 */
static FILE *out;
static char *out_line;          /* the line being written */
static size_t out_len, out_size;
static unsigned int depth;      /* blocks open */
static bool extern_c;           /* inside extern "C" { } */

static void write_line(void)
{
    const char *text = out_line + strspn(out_line, "\t");
    unsigned int tabs = (unsigned int)(text - out_line);
    size_t len = strlen(text);
    unsigned int i;

    if (strstr(text, "${")) {
        fail("internal error: placeholder in an argument of emit(): %s", text);
    }
    if (text[0] == '}' || (current->rust && text[0] == ']')) {
        if (depth > 0) {
            depth--;
        } else if (extern_c) {
            extern_c = false;
        } else {
            fail("internal error: unbalanced } in the generated code");
        }
    }
    if (text[0] && (current->rust || text[0] != '#')) {
        for (i = 0; i < depth + tabs; i++) {
            fputs(current->rust ? "    " : "\t", out);
        }
    }
    fprintf(out, "%s\n", text);
    if (len > 0 && (text[len - 1] == '{' || (current->rust && text[len - 1] == '['))) {
        if (!strcmp(text, "extern \"C\" {")) {
            extern_c = true;
        } else {
            depth++;
        }
    }
    out_len = 0;
}

/* Writes generated code: printf with the placeholders of expand() */
static void emit(const char *fmt, ...)
{
    const char *s;
    va_list ap;

    va_start(ap, fmt);
    s = vstr(fmt, ap);
    va_end(ap);
    for (; *s; s++) {
        if (out_len + 1 >= out_size) {
            out_size = 2 * out_size + 256;
            out_line = realloc(out_line, out_size);
            if (!out_line) {
                fail("out of memory");
            }
        }
        if (*s == '\n') {
            out_line[out_len] = 0;
            write_line();
        } else {
            out_line[out_len++] = *s;
        }
    }
}

/* Checks that a generated file ended with all its lines and blocks closed */
static void check_output_complete(void)
{
    if (out_len || depth || extern_c) {
        fail("internal error: unbalanced braces in the generated code");
    }
}

static const char *hex(reg_t value, unsigned int digits)
{
    return str("0x%0*" PRIx64, (int)digits, value);
}

/* A register-sized constant */
static const char *rconst(const struct gen *g, reg_t value)
{
    return hex(value, g->tbits / 4);
}

/* expr cast back to the CRC type, if needed */
static const char *cast(const struct gen *g, const char *expr)
{
    return g->narrow ? str("(${type})(%s)", expr) : expr;
}

/* The register shifted left; see the type rules above */
static const char *crc_shl(const struct gen *g, unsigned int n)
{
    if (g->custom_type) {
        return str("((crc << %u) & %s)", n, rconst(g, g->tmask));
    }
    if (g->custom_table && g->tbits < 32) {
        return str("((uint32_t)crc << %u)", n);
    }
    return str("(crc << %u)", n);
}

/*
 * Byte k of a register held in var, which has bits bits, in the order the
 * register meets the message: byte 0 goes with the first message byte.
 * Masked unless it is the most significant byte.
 */
static const char *register_byte(const struct gen *g, const char *var, unsigned int bits,
                                 unsigned int k)
{
    unsigned int s = g->m.refin ? 8 * k : bits - 8 * (k + 1);
    bool top = s == bits - 8;

    if (s == 0) {
        return top ? var : str("%s & 0xff", var);
    }
    return top ? str("%s >> %u", var, s) : str("(%s >> %u) & 0xff", var, s);
}

/* Lookup in 256-entry sub-table part of the table */
static const char *lookup(unsigned int part, const char *index)
{
    return part ? str("${table}[0x%x + (%s)]", part * 0x100, index) : str("${table}[%s]", index);
}

/*
 * Table layout: parts sub-tables of 2^value_bits entries each. An entry is
 * the register after processing its index as value_bits message bits,
 * followed by part_zero_bits() zero bits.
 */
struct table_layout {
    unsigned int parts;
    unsigned int value_bits;
    unsigned int zero_bits;     /* zero bits per part */
    unsigned int skip_from;     /* parts from skip_from have skip_bits more */
    unsigned int skip_bits;
};

static struct table_layout table_layout(const struct gen *g)
{
    struct table_layout none = { 0, 0, 0, 0, 0 };
    struct table_layout nibble = { 1, 4, 0, 0, 0 };
    struct table_layout nibble2 = { 2, 4, 4, 0, 0 };
    struct table_layout byte = { 1, 8, 0, 0, 0 };
    struct table_layout word = { 4, 8, 8, 0, 0 };
    /*
     * Parts 0-7: a byte of a 64-bit word, followed by the rest of the word as
     * 0-7 zero bytes. Parts 8-15, unless the interleave level is 1: the same,
     * also followed by the other interleave - 1 words of the group.
     */
    struct table_layout interleaved = {
        g->interleave > 1 ? 16 : 8, 8, 8, 8, g->interleave > 1 ? 64 * (g->interleave - 2) : 0
    };

    switch (g->algo) {
    case ALGO_BITWISE: return none;
    case ALGO_NIBBLE: return nibble;
    case ALGO_NIBBLE2: return nibble2;
    case ALGO_BYTE: return byte;
    case ALGO_WORD: return word;
    case ALGO_INTERLEAVED: return interleaved;
    case ALGO_XOR_FOLD:
    case ALGO_CLMUL: return interleaved;
    }
    return none;
}

static unsigned int part_zero_bits(struct table_layout l, unsigned int part)
{
    return part * l.zero_bits + (part >= l.skip_from ? l.skip_bits : 0);
}

static unsigned int table_size(const struct gen *g)
{
    struct table_layout l = table_layout(g);

    return l.parts << l.value_bits;
}

/*
 * Table entry: the register, in the generated code's layout, after
 * processing `bits` bits of value from a zero register, followed by
 * zero_bits zero bits
 */
static reg_t table_entry(const struct gen *g, unsigned int value, unsigned int bits,
                         unsigned int zero_bits)
{
    const struct model *m = &g->m;
    reg_t reg;

    if (m->refin) {
        reg = feed_bits(m, 0, reflect(value, bits), bits);
        reg = feed_bits(m, reg, 0, zero_bits);
        return reflect(reg, m->width);
    }
    reg = feed_bits(m, 0, value, bits);
    reg = feed_bits(m, reg, 0, zero_bits);
    return reg << g->shift;
}

/*
 * Values for an array initializer, as many on a line as fit in 80 columns
 * (a power of two). more: more values follow in the same array.
 */
static void emit_values(const reg_t *values, unsigned int count, unsigned int digits,
                        bool more)
{
    unsigned int per_line = 1;
    unsigned int i;

    while (8 + (digits + 4) * per_line * 2 <= 80) {
        per_line *= 2;
    }
    for (i = 0; i < count; i++) {
        const char *sep = i + 1 < count ? ((i + 1) % per_line ? ", " : ",\n")
                                         : (more ? ",\n" : "\n");
        emit("%s%s", hex(values[i], digits), sep);
    }
}

/* Rust can put the interleaved lookups in a separately compiled table. */
static void emit_table_parts(const struct gen *g, unsigned int first, unsigned int count)
{
    struct table_layout l = table_layout(g);
    unsigned int entries = 1u << l.value_bits;
    reg_t values[256];
    unsigned int part, i;

    if (g->rust) {
        emit("#[rustfmt::skip]\n"
             "static %s: [${type}; %u] = [\n", first == 1 ? "WORDS" : "TABLE", count * entries);
    } else {
        emit("const ${table_type} ${table}[%u] = {\n", table_size(g));
    }
    for (part = first; part < first + count; part++) {
        if (l.parts > 1) {
            unsigned int zeros = part_zero_bits(l, part);
            const char *what = l.value_bits == 4 ? "nibble" : "byte";

            if (zeros == 0) {
                emit("%s/* %s */\n", part ? "\n" : "", what);
            } else if (l.value_bits == 4) {
                emit("\n/* %s followed by %u zero bits */\n", what, zeros);
            } else {
                emit("%s/* %s followed by %u zero byte%s */\n", part == first ? "" : "\n",
                     what, zeros / 8,
                     zeros > 8 ? "s" : "");
            }
        }
        for (i = 0; i < entries; i++) {
            values[i] = table_entry(g, i, l.value_bits, part_zero_bits(l, part));
        }
        emit_values(values, entries, g->tbits / 4, part + 1 < first + count);
    }
    emit(g->rust ? "];\n" : "};\n");
}

/* The body of name_next(): add one byte to the CRC */
static void emit_next_body(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int t = g->tbits;
    const char *e;

    /* XOR the byte into the register: at the bottom with refin, else at the top */
    if (g->algo == ALGO_BITWISE || g->algo == ALGO_NIBBLE || g->algo == ALGO_NIBBLE2) {
        if (m->refin || t == 8) {
            emit("crc ^= byte;\n");
        } else if (t == 16 && !g->custom_type) {
            /* Promote to unsigned before shifting on targets with 16-bit int. */
            emit("crc ^= (uint16_t)((uint16_t)byte << 8);\n");
        } else {
            emit("crc ^= (${type})byte << %u;\n", t - 8);
        }
    }

    switch (g->algo) {
    case ALGO_BITWISE:
        emit("for (int i = 0; i < 8; i++) {\n");
        if (m->refin) {
            e = str("(crc & 1) ? (crc >> 1) ^ %s : crc >> 1",
                    rconst(g, reflect(m->poly, m->width)));
        } else {
            const char *shl = crc_shl(g, 1);
            e = str("(crc & %s) ? %s ^ %s : %s", rconst(g, (reg_t)1 << (t - 1)), shl,
                    rconst(g, m->poly << g->shift), shl);
        }
        emit(    "crc = %s;\n", cast(g, e));
        emit("}\n");
        emit("return crc;\n");
        break;

    case ALGO_NIBBLE:
        if (m->refin) {
            e = str("(crc >> 4) ^ ${table}[crc & 0xf]");
        } else {
            e = str("%s ^ ${table}[crc >> %u]", crc_shl(g, 4), t - 4);
        }
        emit("crc = %s;\n", cast(g, e));
        emit("crc = %s;\n", cast(g, e));
        emit("return crc;\n");
        break;

    case ALGO_NIBBLE2:
        if (m->refin && t == 8) {
            e = str("${table}[crc >> 4] ^ ${table}[(crc & 0xf) + 16]");
        } else if (m->refin) {
            e = str("(crc >> 8) ^ ${table}[(crc >> 4) & 0xf] ^ ${table}[(crc & 0xf) + 16]");
        } else if (t == 8) {
            e = str("${table}[crc & 0xf] ^ ${table}[(crc >> 4) + 16]");
        } else {
            e = str("%s ^ ${table}[(crc >> %u) & 0xf] ^ ${table}[(crc >> %u) + 16]",
                    crc_shl(g, 8), t - 8, t - 4);
        }
        emit("crc = %s;\n", cast(g, e));
        emit("return crc;\n");
        break;

    case ALGO_BYTE:
    case ALGO_WORD:
    case ALGO_INTERLEAVED:
    case ALGO_XOR_FOLD:
    case ALGO_CLMUL:
        /* 256-entry table, or the first 256 entries of a larger table */
        if (t == 8) {
            e = str("${table}[crc ^ byte]");
        } else if (m->refin) {
            e = str("(crc >> 8) ^ ${table}[(crc ^ byte) & 0xff]");
        } else {
            e = str("%s ^ ${table}[(crc >> %u) ^ byte]", crc_shl(g, 8), t - 8);
        }
        emit("return %s;\n", cast(g, e));
        break;
    }
}

/* The body of name_next4() for 8-bit registers: add the bytes p[0..3] */
static void emit_next4_bytes(void)
{
    emit("return (${type})(\n"
             "\t${table}[0x300 + (crc ^ p[0])] ^\n"
             "\t${table}[0x200 + p[1]] ^\n"
             "\t${table}[0x100 + p[2]] ^\n"
             "\t${table}[p[3]]);\n");
}

/*
 * The body of name_next4() for wider registers: add a 32-bit word, first
 * byte in the low bits with refin, else in the high bits
 */
static void emit_next4_word(const struct gen *g)
{
    const struct model *m = &g->m;
    const char *var = "x";
    unsigned int bits = 32;
    const char *e = "";
    unsigned int k;

    if (g->tbits == 64) {
        /* Half of the register meets the word; the other half shifts on */
        var = "crc";
        bits = 64;
        if (m->refin) {
            emit("crc ^= w;\n");
            e = "(crc >> 32) ^\n\t";
        } else {
            emit("crc ^= (${type})w << 32;\n");
            e = str("%s ^\n\t", crc_shl(g, 32));
        }
    } else if (g->tbits == 32 && !g->custom_type) {
        emit("uint32_t x = crc ^ w;\n\n");
    } else if (m->refin || g->tbits == 32) {
        emit("uint32_t x = (uint32_t)crc ^ w;\n\n");
    } else {
        emit("uint32_t x = ((uint32_t)crc << %u) ^ w;\n\n", 32 - g->tbits);
    }

    /* Four independent lookups */
    for (k = 0; k < 4; k++) {
        e = str("%s%s%s", e, lookup(3 - k, register_byte(g, var, bits, k)),
                k < 3 ? " ^\n\t" : "");
    }
    if (g->narrow) {
        emit("return (${type})(\n\t%s);\n", e);
    } else {
        emit("return\n\t%s;\n", e);
    }
}

/*
 * The interleaved algorithm: interleave CRCs are calculated at once, on the
 * words of groups of interleave 64-bit words, as described by Kadatch and
 * Jenkins (2010), section 4.11. The CRCs, and the CRC while it is added a
 * word at a time, are held in uint64_t, in the same layout as the register:
 * in the top bits without refin.
 */

/*
 * The body of a function that adds a word to a CRC: c is the CRC XORed with
 * the word. The eight lookups are in parts first_part to first_part + 7.
 */
static void emit_word_step(const struct gen *g, unsigned int first_part)
{
    const char *e = "";
    unsigned int k;

    for (k = 0; k < 8; k++) {
        e = str("%s%s%s", e, lookup(first_part + 7 - k, register_byte(g, "c", 64, k)),
                k < 7 ? " ^\n\t" : "");
    }
    if (g->tbits == 64 && !g->narrow) {
        emit("return\n\t%s;\n", e);
    } else if (g->tbits == 64 || g->m.refin) {
        emit("return (uint64_t)(\n\t%s);\n", e);
    } else {
        emit("return (uint64_t)(\n\t%s) << %u;\n", e, 64 - g->tbits);
    }
}

static void emit_interleaved_helpers(const struct gen *g)
{
    const struct model *m = &g->m;

    emit("#if defined(__GNUC__)\n"
         "#define ${NAME}_ALIGNED8(p) ((const uint8_t *)__builtin_assume_aligned((p), 8))\n"
         "#else\n"
         "#define ${NAME}_ALIGNED8(p) (p)\n"
         "#endif\n\n");
    emit("/*\n"
         " * Read 8 bytes as a %s-endian value. Compilers turn this into a\n"
         " * single load, plus a byte swap on %s-endian machines.\n"
         " */\n", m->refin ? "little" : "big", m->refin ? "big" : "little");
    if (m->refin) {
        emit("static inline uint64_t ${name}_load64(const uint8_t *p)\n"
             "{\n"
                 "return (uint64_t)p[0] | (uint64_t)p[1] << 8 | (uint64_t)p[2] << 16 |\n"
                 "       (uint64_t)p[3] << 24 | (uint64_t)p[4] << 32 | (uint64_t)p[5] << 40 |\n"
                 "       (uint64_t)p[6] << 48 | (uint64_t)p[7] << 56;\n"
             "}\n\n");
    } else {
        emit("static inline uint64_t ${name}_load64(const uint8_t *p)\n"
             "{\n"
                 "return (uint64_t)p[0] << 56 | (uint64_t)p[1] << 48 | (uint64_t)p[2] << 40 |\n"
                 "       (uint64_t)p[3] << 32 | (uint64_t)p[4] << 24 | (uint64_t)p[5] << 16 |\n"
                 "       (uint64_t)p[6] << 8 | (uint64_t)p[7];\n"
             "}\n\n");
    }

    emit("/* Add a word to the CRC; c is the CRC XORed with the word */\n"
         "static inline uint64_t ${name}_word(uint64_t c)\n"
         "{\n");
    emit_word_step(g, 0);
    emit("}\n\n");

    if (g->interleave > 1) {
        emit("/*\n"
             " * Add a word to one of the interleaved CRCs, and skip the other %u word%s\n"
             " * of the group; c is the CRC XORed with the word\n"
             " */\n"
             "static inline uint64_t ${name}_word_skip(uint64_t c)\n"
             "{\n", g->interleave - 1, g->interleave == 2 ? "" : "s");
        emit_word_step(g, 8);
        emit("}\n\n");
    }
}

/* The register, crc, as a uint64_t in the layout of ${name}_word() */
static const char *crc_to_word(const struct gen *g)
{
    if (!g->m.refin && g->tbits < 64) {
        return str("(uint64_t)crc << %u", 64 - g->tbits);
    }
    return g->custom_type ? "(uint64_t)crc" : "crc";
}

/* And back: c, in the layout of ${name}_word(), as a register value */
static const char *crc_from_word(const struct gen *g, const char *c)
{
    if (!g->m.refin && g->tbits < 64) {
        return str("(${type})(%s >> %u)", c, 64 - g->tbits);
    }
    return g->tbits == 64 && !g->custom_type ? c : str("(${type})%s", c);
}

/* The part of name_update() that adds whole words */
static void emit_interleaved_loop(const struct gen *g)
{
    unsigned int n = g->interleave;
    unsigned int group = 8 * n;
    unsigned int j;

    emit("/* Single bytes until p is aligned for 64-bit reads */\n"
         "while (len > 0 && ((uintptr_t)p & 7) != 0) {\n"
             "crc = ${name}_next(crc, *p++);\n"
             "len--;\n"
         "}\n\n");

    emit("uint64_t c = %s;\n\n", crc_to_word(g));

    if (n > 1) {
        const char *others = "";

        for (j = 1; j < n; j++) {
            others = str("%s, c%u = 0", others, j);
        }
        emit("if (len >= %u) {\n"
                 "/* %u interleaved CRCs, one for each word of a %u-byte group */\n"
                 "uint64_t c0 = c%s;\n\n"
                 "/* All groups but the last */\n"
                 "while (len >= %u) {\n", 2 * group, n, group, others, 2 * group);
        for (j = 0; j < n; j++) {
            emit(    "c%u = ${name}_word_skip(c%u ^ ${name}_load64(${NAME}_ALIGNED8(p%s)));\n",
                     j, j, j ? str(" + %u", 8 * j) : "");
        }
        emit(        "p += %u;\n"
                     "len -= %u;\n"
                 "}\n\n"
                 "/* The last group: one CRC again, adding each interleaved CRC before its word */\n"
                 "c = ${name}_word(c0 ^ ${name}_load64(${NAME}_ALIGNED8(p)));\n",
                 group, group);
        for (j = 1; j < n; j++) {
            emit("c = ${name}_word(c ^ c%u ^ ${name}_load64(${NAME}_ALIGNED8(p + %u)));\n",
                 j, 8 * j);
        }
        emit(    "p += %u;\n"
                 "len -= %u;\n"
             "}\n", group, group);
    }

    emit("/* Whole words */\n"
         "while (len >= 8) {\n"
             "c = ${name}_word(c ^ ${name}_load64(${NAME}_ALIGNED8(p)));\n"
             "p += 8;\n"
             "len -= 8;\n"
         "}\n");
    emit("crc = %s;\n", crc_from_word(g, "c"));
}

/*
 * The clmul algorithm: carry-less multiplication, as described by Gopal et
 * al., "Fast CRC Computation for Generic Polynomials Using PCLMULQDQ
 * Instruction" (Intel, 2009). The message is a polynomial; a 128-bit block of
 * it, multiplied by x^d mod P, moves forward over the d bits that follow it,
 * without changing the CRC. Four blocks are moved forward at a time, then
 * combined. Fold any trailing bytes into the last block and reduce it
 * modulo the CRC polynomial. Short inputs use the byte table. CPUs without
 * the instructions use the interleaved code for longer inputs.
 */

/* 16-byte blocks moved forward at a time */
#ifndef CLMUL_BLOCKS
#define CLMUL_BLOCKS 4
#endif

#if CLMUL_BLOCKS < 1
#error "CLMUL_BLOCKS must be positive"
#endif

/* x^n mod P, in normal form */
static reg_t xpow_mod(const struct model *m, unsigned int n)
{
    return feed_bits(m, 1, 0, n);
}

/*
 * An XOR fold subtracts shifted copies of a sparse polynomial Q. For a
 * block size of b bits and generator polynomial P of degree w, require
 * x^w Q(x^b) = 0 mod P. The CRC already appends w zero bits, so this also
 * handles factors of x in P. Evaluating at the actual block size accounts
 * for repeated factors without factoring P.
 */

/* Choose k more positive exponents below limit. The constant term is fixed. */
static bool fold_terms(const reg_t powers[], unsigned int *taps,
                       unsigned int k, unsigned int limit, reg_t residue)
{
    for (unsigned int i = k; i < limit; i++) {
        taps[0] = i;
        reg_t r = residue ^ powers[i];
        if (k == 1 ? !r : fold_terms(powers, taps + 1, k - 1, i, r)) {
            return true;
        }
    }
    return false;
}

/*
 * Try up to six terms spanning at most 32 AVX2 vectors. For each term
 * count find the shortest span. Charge eight vectors per extra term to
 * balance the number of XORs against the cost of finishing a longer state.
 */
static struct fold_plan sparse_fold(const struct model *m)
{
    struct fold_plan best = { 0 };
    unsigned int score = 32 + 8 * 6 + 1;
    reg_t powers[33];

    powers[0] = m->poly;    /* x^w mod P */
    for (unsigned int i = 1; i <= 32; i++) {
        powers[i] = feed_bits(m, powers[i - 1], 0, 256);
    }
    for (unsigned int count = 3; count <= 6; count++) {
        struct fold_plan plan = { .kind = FOLD_SPARSE, .cutoff = 4096, .count = count };
        for (unsigned int d = count - 1; d <= 32 && d + 8 * count < score; d++) {
            if (fold_terms(powers, plan.taps + 1, count - 2, d, powers[0] ^ powers[d])) {
                plan.taps[0] = d;
                score = d + 8 * count;
                best = plan;
                break;
            }
        }
    }
    if (m->width == 16 && (m->poly == 0x1021 || m->poly == 0x8005)) {
        best.cutoff = 640;
    }
    return best;
}

/*
 * Look for a sum of six, eight or twelve byte-spaced powers equal to zero.
 * Two triples with equal residues give a six-term multiple. For wider
 * CRCs, use a four-list birthday search over pairs or triples.
 * Partition triples by their residue. Fix the low bits for the whole
 * round and bucket by the next 14 bits. Keep the remaining bits for
 * exact comparisons. The caps trade search coverage for bounded work.
 */
#define FOLD_BUCKETS 16384
#define FOLD_SLOTS (UINT32_C(1) << 19)

struct fold_search {
    reg_t powers[2048];
    unsigned int head[8192], next[2048];
    unsigned int count[FOLD_BUCKETS];
    reg_t high[FOLD_BUCKETS][16];
    uint16_t terms[FOLD_BUCKETS][16][3];
    uint32_t slots[FOLD_SLOTS];
};

/*
 * Cancel matching terms, then remove the common power of x. The residues
 * include x^width, so factors of x in the generator are already covered.
 */
static bool mixed_terms(struct fold_plan *plan, const uint16_t *groups[], unsigned int n)
{
    unsigned int t[12];
    unsigned int count = 0;
    for (unsigned int i = 0; i < n; i++) {
        for (unsigned int j = 0; j < 3; j++) {
            unsigned int v = groups[i][j], k = 0;
            while (k < count && t[k] > v) k++;
            if (k < count && t[k] == v) {
                count--;
                for (; k < count; k++) t[k] = t[k + 1];
            } else {
                for (unsigned int p = count; p > k; p--) t[p] = t[p - 1];
                t[k] = v;
                count++;
            }
        }
    }
    /* Keep feedback loads away from recent stores in the XOR loop. */
    if (count < 4 || t[0] - t[1] < (count <= 6 ? 96 : 192) ||
        t[count - 2] - t[count - 1] < 8) {
        return false;
    }
    unsigned int shift = t[count - 1];
    for (unsigned int i = 0; i < count; i++) t[i] -= shift;
    /*
     * Prefer fewer XORs, then a smaller ring and a shorter final drain.
     * Keep the first match on ties.
     */
    if (!plan->count || count < plan->count ||
        (count == plan->count && t[0] < plan->taps[0])) {
        memcpy(plan->taps, t, count * sizeof(*t));
        plan->count = count;
    }
    return true;
}

static bool mixed_round(struct fold_search *s, struct fold_plan *plan, unsigned int n,
                        unsigned int bits, unsigned int a, unsigned int b)
{
    unsigned int mask = (1u << bits) - 1;
    unsigned int attempts = 4096;    /* includes matches that cancel completely */
    uint32_t triples = 0;

    /*
     * Insert powers below j, visiting each i > j > k at most once.
     * In the four-pair round fix k at zero. Its four copies cancel,
     * so we can use the same storage and join for pairs and triples.
     */
    memset(s->count, 0, sizeof(s->count));
    memset(s->head, 0, sizeof(s->head));
    for (unsigned int j = 1; j < n; j++) {
        if (j == 1 || bits != 4) {
            unsigned int index = (unsigned int)s->powers[j - 1] & mask;
            s->next[j - 1] = s->head[index];
            s->head[index] = j;    /* one-based */
        }
        for (unsigned int i = j + 1; i < n; i++) {
            reg_t pair = s->powers[i] ^ s->powers[j];
            for (unsigned int p = s->head[(pair ^ a) & mask]; p; p = s->next[p - 1]) {
                if (++triples > 200000) goto join;
                reg_t r = (pair ^ s->powers[p - 1]) >> bits;
                unsigned int h = r & (FOLD_BUCKETS - 1);
                unsigned int pos = s->count[h];
                if (pos == 16) continue;
                uint16_t *t = s->terms[h][pos];
                t[0] = (uint16_t)i;
                t[1] = (uint16_t)j;
                t[2] = (uint16_t)(p - 1);
                s->high[h][pos] = r >> 14;
                s->count[h]++;
                if (!b) {
                    for (unsigned int k = 0; k < pos; k++) {
                        if (s->high[h][k] == s->high[h][pos]) {
                            const uint16_t *groups[] = { t, s->terms[h][k] };
                            if (mixed_terms(plan, groups, 2)) return true;
                            if (!--attempts) return false;
                        }
                    }
                }
            }
        }
    }
join:
    if (!b) return false;

    /*
     * Pair triples whose buckets differ by the same odd b. Only the
     * high bits of the two XORs need to match. A slot holds a 10-bit
     * fingerprint, the even bucket and two four-bit positions. Check
     * the full value on a hit. Replacement may discard valid solutions.
     */
    memset(s->slots, 0, sizeof(s->slots));
    for (unsigned int h = 0; h < FOLD_BUCKETS; h += 2) {
        for (unsigned int i = 0; i < s->count[h]; i++) {
            for (unsigned int j = 0; j < s->count[h ^ b]; j++) {
                reg_t z = s->high[h][i] ^ s->high[h ^ b][j];
                uint32_t index = (uint32_t)((z * UINT64_C(0x9e3779b97f4a7c15)) >> 45);
                uint32_t old = s->slots[index];
                uint32_t tag = (uint32_t)(z & 1023) << 22;
                s->slots[index] = tag | ((uint32_t)h << 8) | (i << 4) | j;
                if (!old || (old >> 22) != (z & 1023)) continue;
                unsigned int u = (old >> 8) & (FOLD_BUCKETS - 1);
                unsigned int v = (old >> 4) & 15, w = old & 15;
                if ((s->high[u][v] ^ s->high[u ^ b][w]) != z) continue;
                const uint16_t *groups[] = { s->terms[h][i], s->terms[h ^ b][j],
                                             s->terms[u][v], s->terms[u ^ b][w] };
                mixed_terms(plan, groups, 4);
                if (!--attempts) return plan->count != 0;
            }
        }
    }
    return plan->count != 0;
}

static struct fold_plan mixed_fold(const struct model *m)
{
    struct fold_plan plan = { 0 };
    struct fold_search *s = malloc(sizeof(*s));
    if (!s) fail("out of memory");
    unsigned int width = m->width;
    for (reg_t p = m->poly; !(p & 1); p >>= 1) width--;
    reg_t r = m->poly;
    for (unsigned int i = 0; i < 2048; i++) {
        /* Mix high bits into the bucket index without changing XOR relations. */
        s->powers[i] = r ^ (r >> 17) ^ (r >> 37) ^ (r >> 51);
        r = feed_bits(m, r, 0, 8);
    }
    /*
     * Try two triples at small effective widths, then four pairs up to
     * 52 bits, then four triples. Bound the work by ranking only the
     * matches within the first successful four-list round.
     * Vary the low bits a and the odd bucket difference b in a fixed
     * order so the result depends only on the model, never elapsed time.
     */
    for (unsigned int round = 0; round < 8; round++) {
        unsigned int a = (1731 + 2417 * round) & 8191;
        unsigned int b = (5377u + 6178u * round) & (FOLD_BUCKETS - 1);
        if ((width <= 34 && mixed_round(s, &plan, 512, 8, a & 255, 0)) ||
            (width <= 42 && mixed_round(s, &plan, 1024, 10, a & 1023, 0)) ||
            (width <= 52 && mixed_round(s, &plan, 2048, 4, a & 15, b)) ||
            mixed_round(s, &plan, 2048, 13, a, b)) {
            /* More taps leave room for more independent CLMUL lanes. */
            plan.kind = FOLD_MIXED;
            plan.vectors = plan.count <= 6 ? 2 : 1;
            plan.lanes = (m->refin ? 6u : 4u) + (plan.count > 8);
            plan.cutoff = plan.count <= 6 && plan.taps[0] <= 1024 ? 16384 : 61440;
            break;
        }
    }
    free(s);
    return plan;
}

static struct fold_plan select_fold(const struct model *m)
{
    struct fold_plan plan = { 0 };

    /*
     * Precomputed folds beyond the search limits. For the dense CRCs,
     * byte-spaced taps let the XOR loop run in parallel with CLMUL.
     */
    if (m->width == 24 && m->poly == 0x864cfb) {
        plan = (struct fold_plan){
            FOLD_SPARSE, 8192, 0, 8, { 33, 28, 19, 14, 12, 4, 3, 0 }, 0, 0
        };
    } else if (m->width == 32 && m->poly == 0xaf) {
        plan = (struct fold_plan){
            FOLD_SPARSE, 8192, 0, 7, { 32, 7, 5, 3, 2, 1, 0 }, 0, 0
        };
    } else if (m->width == 32 && m->poly == 0x04c11db7) {
        plan = (struct fold_plan){
            FOLD_MIXED, 4096, 0, 5, { 300, 155, 117, 89, 0 }, m->refin ? 6 : 4, 2
        };
    } else if (m->width == 64 && m->poly == UINT64_C(0x42f0e1eba9ea3693)) {
        plan = (struct fold_plan){
            FOLD_MIXED, 16384, 0, 8, { 1403, 1286, 1251, 1162, 1008, 509, 153, 0 },
            m->refin ? 6 : 4, 1
        };
    } else if (m->width == 64 && m->poly == UINT64_C(0xad93d23594c93659)) {
        plan = (struct fold_plan){
            FOLD_MIXED, 32768, 0, 10, { 1973, 1567, 1548, 1479, 1350, 1218, 935, 625, 135, 0 },
            m->refin ? 7 : 5, 1
        };
    }
    if (plan.kind != FOLD_NONE) {
        unsigned int bits = plan.kind == FOLD_MIXED ? 8 : 256;
        reg_t r = 0;
        for (unsigned int i = 0; i < plan.count; i++) {
            r ^= xpow_mod(m, plan.taps[i] * bits);
        }
        if (r) {
            fail("internal error: invalid XOR folding polynomial");
        }
        return plan;
    }

    /* A short byte period permits a simple striped XOR accumulator. */
    if (!m->poly) {
        return plan;
    }
    reg_t r = m->poly;
    for (unsigned int i = 1; i <= 512; i++) {
        r = feed_bits(m, r, 0, 8);
        if (r == m->poly) {
            /*
             * For short periods, fit the largest multiple into four
             * vectors. This avoids loading a fifth vector for a few
             * bytes. For longer periods, cover at least 127 bytes.
             */
            plan.kind = FOLD_PERIOD;
            plan.period = i <= 16 ? 128 / i * i : (126 / i + 1) * i;
            plan.cutoff = plan.period <= 256 ? 1024 : 2048;
            return plan;
        }
    }
    plan = sparse_fold(m);
    if (plan.kind != FOLD_NONE) return plan;

    plan = mixed_fold(m);
    if (plan.kind == FOLD_MIXED) {
        /* Verify at byte spacing using the original polynomial. */
        reg_t check = 0;
        for (unsigned int i = 0; i < plan.count; i++) {
            check ^= feed_bits(m, m->poly, 0, 8 * plan.taps[i]);
        }
        if (check) fail("internal error: invalid mixed polynomial");
    }
    return plan;
}

/*
 * For a normal CRC of at most eight bits we can fold in input byte order
 * and reverse just the final block. In GF(2), (x^n mod P)^8 is congruent
 * to x^(8n). The eighth power puts one coefficient in each byte, so a
 * product shifts whole bytes without changing the order of bits in them.
 *
 * With the first byte in the low lane, coefficient i goes in byte 7-i.
 * After reversing the product this advances a byte by i-7 positions.
 * To advance by d bytes, use n=d+7 for the low lane and n=d-1 for the
 * high lane, whose input starts eight bytes later.
 */
static bool clmul_reverse_last(const struct model *m)
{
    return !m->refin && m->width <= 8;
}

static reg_t clmul_byte_constant(const struct model *m, unsigned int n)
{
    reg_t r = xpow_mod(m, n);
    reg_t k = 0;

    for (unsigned int i = 0; i < 8; i++) {
        k = (k << 8) | ((r >> i) & 1);
    }
    return k;
}

/*
 * The constants for moving a 128-bit block forward over distance bits:
 * x^(distance + 64) mod P for its first 64 bits and x^distance mod P for the
 * others. With refin, the block's first 64 bits are in the low lane, and the
 * constants are reflected, and one less in degree, as a reflected carry-less
 * product comes out one bit lower than the reflected product.
 */
static const char *clmul_constants(const struct gen *g, unsigned int distance)
{
    const struct model *m = &g->m;
    reg_t hi, lo;

    if (clmul_reverse_last(m)) {
        hi = clmul_byte_constant(m, distance / 8 - 1);
        lo = clmul_byte_constant(m, distance / 8 + 7);
    } else if (m->refin) {
        hi = reflect(xpow_mod(m, distance - 1), 64);
        lo = reflect(xpow_mod(m, distance + 63), 64);
    } else {
        hi = xpow_mod(m, distance + 64);
        lo = xpow_mod(m, distance);
    }

    if (g->rust) {
        return str("0x%016" PRIx64 "%016" PRIx64, hi, lo);
    }
    return str("${name}_v128_make(%s, %s)", hex(hi, 16), hex(lo, 16));
}

/*
 * Barrett reduction of a folded block A. Pad P to degree 64 so the
 * remainder of A*x^64 has the same alignment as the running CRC.
 * Divide x^192 by this modulus to get a 129-bit reciprocal. Bits 128
 * through 191 of A times the reciprocal give the low 64 quotient bits,
 * all we need to recover the remainder with one more multiplication.
 * For a single 64-bit word the leading half of A is zero, leaving only
 * one product with the reciprocal. The reflected layout puts the word
 * in the high lane, the normal layout in the low lane.
 */
struct reduction {
    reg_t hi, lo, poly;
    bool top;
};

static struct reduction clmul_reduction(const struct model *m)
{
    reg_t p = m->poly << (64 - m->width);
    reg_t rem = p, hi = 0, lo = 0;

    /* The leading quotient bit is implicit. Divide for 128 more bits. */
    for (unsigned int i = 0; i < 128; i++) {
        reg_t bit = rem >> 63;
        rem = (rem << 1) ^ (bit ? p : 0);
        hi = (hi << 1) | (lo >> 63);
        lo = (lo << 1) | bit;
    }
    if (m->refin) {
        /* Reflect all 129 and 65 bits, including the leading ones. */
        return (struct reduction){ (reflect(lo, 64) << 1) | (hi & 1),
                                  (reflect(hi, 64) << 1) | 1,
                                  (reflect(p, 64) << 1) | 1, (p & 1) != 0 };
    }
    return (struct reduction){ hi, lo, p, false };
}

static void emit_clmul_finish(const struct gen *g, bool arm)
{
    struct reduction r = clmul_reduction(&g->m);
    bool ref = g->m.refin;

    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_tail(\n"
             "\t${name}_v128 a, ${name}_v128 last, ${name}_v128 k, const uint8_t *head, const uint8_t *rest)\n"
         "{\n");
    if (arm) {
        emit("uint8x16_t bytes = vreinterpretq_u8_u64(a);\n"
             "uint8x16_t first = vqtbl1q_u8(bytes, vld1q_u8(head));\n"
             "uint8x16_t end = vqtbx1q_u8(vreinterpretq_u8_u64(last), bytes, vld1q_u8(rest));\n\n"
             "return veorq_u64(${name}_v128_advance(vreinterpretq_u64_u8(first), k),\n"
             "                 vreinterpretq_u64_u8(end));\n");
    } else {
        emit("__m128i first = _mm_shuffle_epi8(a, _mm_loadu_si128((const void *)head));\n"
             "__m128i mask = _mm_loadu_si128((const void *)rest);\n"
             "__m128i end = _mm_shuffle_epi8(a, mask);\n\n"
             "end = _mm_or_si128(end, _mm_and_si128(last, _mm_cmpgt_epi8(_mm_setzero_si128(), mask)));\n"
             "return _mm_xor_si128(${name}_v128_advance(first, k), end);\n");
    }
    emit("}\n\n"
         "/* Barrett reduction. A single word needs only one reciprocal product. */\n"
         "${NAME}_CLMUL_TARGET static inline uint64_t ${name}_reduce(${name}_v128 a, int single_word)\n"
         "{\n");
    if (arm) {
        emit("uint64_t lo = vgetq_lane_u64(a, 0), hi = vgetq_lane_u64(a, 1);\n"
             "const uint64_t inv_lo = %s, inv_hi = %s;\n", hex(r.lo, 16), hex(r.hi, 16));
        if (ref) {
            emit("uint64_t q = (uint64_t)vmull_p64(hi, inv_lo);\n\n"
                 "if (!single_word) {\n"
                     "q ^= (uint64_t)vmull_p64(lo, inv_hi) ^ (uint64_t)(vmull_p64(lo, inv_lo) >> 64);\n"
                 "}\n"
                 "return (uint64_t)(vmull_p64(q, %s) >> 64)%s;\n", hex(r.poly, 16), r.top ? " ^ q" : "");
        } else {
            emit("poly128_t cross = vmull_p64(lo, inv_hi);\n"
                 "uint64_t q = lo;\n\n"
                 "if (!single_word) {\n"
                     "cross ^= vmull_p64(hi, inv_lo);\n"
                     "q ^= (uint64_t)vmull_p64(hi, inv_hi);\n"
                 "}\n"
                 "q ^= (uint64_t)(cross >> 64);\n"
                 "return (uint64_t)vmull_p64(q, %s);\n", hex(r.poly, 16));
        }
    } else {
        emit("const __m128i inv = ${name}_v128_make(%s, %s);\n"
             "const __m128i mod = ${name}_v128_make(0, %s);\n",
             hex(r.hi, 16), hex(r.lo, 16), hex(r.poly, 16));
        if (ref) {
            emit("__m128i q = _mm_clmulepi64_si128(a, inv, 0x01);\n\n"
                 "if (!single_word) {\n"
                     "__m128i low = _mm_clmulepi64_si128(a, inv, 0x00);\n"
                     "q = _mm_xor_si128(q, _mm_clmulepi64_si128(a, inv, 0x10));\n"
                     "q = _mm_xor_si128(q, _mm_srli_si128(low, 8));\n"
                 "}\n"
                 "__m128i out = _mm_srli_si128(_mm_clmulepi64_si128(q, mod, 0), 8);\n");
            if (r.top) emit("out = _mm_xor_si128(out, q);\n");
        } else {
            emit("__m128i cross = _mm_clmulepi64_si128(a, inv, 0x10);\n"
                 "__m128i q = a;\n\n"
                 "if (!single_word) {\n"
                     "cross = _mm_xor_si128(cross, _mm_clmulepi64_si128(a, inv, 0x01));\n"
                     "q = _mm_xor_si128(q, _mm_clmulepi64_si128(a, inv, 0x11));\n"
                 "}\n"
                 "q = _mm_xor_si128(q, _mm_srli_si128(cross, 8));\n"
                 "__m128i out = _mm_clmulepi64_si128(q, mod, 0);\n");
        }
        emit("\nreturn (uint64_t)_mm_cvtsi128_si64(out);\n");
    }
    emit("}\n\n");
}

static void emit_clmul_load(const struct gen *g, const char *load)
{
    bool reverse = !g->m.refin && !clmul_reverse_last(&g->m);

    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_load(const uint8_t *p)\n"
         "{\n"
             "return %s;\n"
         "}\n\n", reverse ? str("${name}_v128_reverse(%s)", load) : load);
}

/*
 * The helpers that differ between CPUs, on 128-bit blocks. Without refin, a
 * block has its first byte most significant at reduction time.
 */
static void emit_clmul_helpers(const struct gen *g)
{
    emit("/*\n"
         " * Carry-less multiplication where the CPU has it: PCLMULQDQ on x86-64 with\n"
         " * GCC or Clang, checked when the program runs; PMULL on 64-bit ARM when the\n"
         " * compiler targets it (with -march=armv8-a+crypto, or by default on Apple\n"
         " * CPUs), or else with Clang 19 or later, checked when the program runs;\n"
         " * that needs libgcc from GCC 14 or later, or compiler-rt, to link. Define\n"
         " * ${NAME}_NO_CLMUL to use only the tables.\n"
         " */\n");

    emit("#if defined(__x86_64__) && defined(__GNUC__) && !defined(${NAME}_NO_CLMUL)\n"
         "#define ${NAME}_CLMUL 1\n"
         "#define ${NAME}_CLMUL_TARGET __attribute__((target(\"pclmul,ssse3\")))\n"
         "#include <immintrin.h>\n\n"
         "typedef __m128i ${name}_v128;\n\n"
         "/* Whether this CPU has the instructions */\n"
         "static inline int ${name}_have_clmul(void)\n"
         "{\n"
             "return __builtin_cpu_supports(\"pclmul\") && __builtin_cpu_supports(\"ssse3\");\n"
         "}\n\n"
         "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_make(uint64_t hi, uint64_t lo)\n"
         "{\n"
             "return _mm_set_epi64x((long long)hi, (long long)lo);\n"
         "}\n\n");
    if (!g->m.refin) {
        emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_reverse(${name}_v128 v)\n"
             "{\n"
                 "return _mm_shuffle_epi8(v, _mm_set_epi8(0, 1, 2, 3, 4, 5, 6, 7,\n"
                 "                                        8, 9, 10, 11, 12, 13, 14, 15));\n"
             "}\n\n");
    }
    emit_clmul_load(g, "_mm_loadu_si128((const void *)p)");
    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_xor(${name}_v128 a, ${name}_v128 b)\n"
         "{\n"
             "return _mm_xor_si128(a, b);\n"
         "}\n\n"
         "/* Both halves of a, multiplied by the matching halves of k, added */\n"
         "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_advance(${name}_v128 a, ${name}_v128 k)\n"
         "{\n"
             "return _mm_xor_si128(_mm_clmulepi64_si128(a, k, 0x00),\n"
             "                     _mm_clmulepi64_si128(a, k, 0x11));\n"
         "}\n\n");

    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_fold(\n"
             "\t${name}_v128 a, ${name}_v128 k, ${name}_v128 data)\n"
         "{\n"
             "__m128i lo = _mm_clmulepi64_si128(a, k, 0x00);\n"
             "__m128i hi = _mm_clmulepi64_si128(a, k, 0x11);\n"
             "__m128i sum = _mm_xor_si128(hi, data);\n\n"
             "/* Let the first XOR run as soon as one product is ready. */\n"
             "#ifdef __has_builtin\n"
             "#if __has_builtin(__builtin_assoc_barrier)\n"
             "sum = __builtin_assoc_barrier(sum);\n"
             "#endif\n"
             "#endif\n"
             "return _mm_xor_si128(sum, lo);\n"
         "}\n\n");
    emit_clmul_finish(g, false);
    emit("#elif defined(__aarch64__) && defined(__AARCH64EL__) && defined(__ARM_NEON) && \\\n"
             "\t!defined(${NAME}_NO_CLMUL) && (defined(__ARM_FEATURE_AES) || (defined(__clang__) && __clang_major__ >= 19))\n"
         "#define ${NAME}_CLMUL 1\n"
         "#include <arm_neon.h>\n\n"
         "typedef uint64x2_t ${name}_v128;\n\n"
         "#ifdef __ARM_FEATURE_AES\n"
         "#define ${NAME}_CLMUL_TARGET\n\n"
         "/* The compiler targets a CPU with the instructions */\n"
         "static inline int ${name}_have_clmul(void)\n"
         "{\n"
             "return 1;\n"
         "}\n"
         "#else\n"
         "#define ${NAME}_CLMUL_TARGET __attribute__((target(\"+aes\")))\n\n"
         "/* Whether this CPU has the instructions */\n"
         "static inline int ${name}_have_clmul(void)\n"
         "{\n"
             "return __builtin_cpu_supports(\"aes\");\n"
         "}\n"
         "#endif\n\n"
         "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_make(uint64_t hi, uint64_t lo)\n"
         "{\n"
             "return vcombine_u64(vcreate_u64(lo), vcreate_u64(hi));\n"
         "}\n\n");
    if (!g->m.refin) {
        emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_reverse(${name}_v128 v)\n"
             "{\n"
                 "uint64x2_t r = vreinterpretq_u64_u8(vrev64q_u8(vreinterpretq_u8_u64(v)));\n\n"
                 "return vextq_u64(r, r, 1);\n"
             "}\n\n");
    }
    emit_clmul_load(g, "vreinterpretq_u64_u8(vld1q_u8(p))");
    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_xor(${name}_v128 a, ${name}_v128 b)\n"
         "{\n"
             "return veorq_u64(a, b);\n"
         "}\n\n"
         "/* Both halves of a, multiplied by the matching halves of k, added */\n"
         "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_advance(${name}_v128 a, ${name}_v128 k)\n"
         "{\n"
             "poly64x2_t pa = vreinterpretq_p64_u64(a);\n"
             "poly64x2_t pk = vreinterpretq_p64_u64(k);\n"
             "poly128_t lo = vmull_p64(vgetq_lane_p64(pa, 0), vgetq_lane_p64(pk, 0));\n"
             "poly128_t hi = vmull_high_p64(pa, pk);\n\n"
             "return veorq_u64(vreinterpretq_u64_p128(lo), vreinterpretq_u64_p128(hi));\n"
         "}\n\n");
    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_fold(\n"
             "\t${name}_v128 a, ${name}_v128 k, ${name}_v128 data)\n"
         "{\n"
             "return veorq_u64(${name}_v128_advance(a, k), data);\n"
         "}\n\n");
    emit_clmul_finish(g, true);
    emit("#endif\n\n");
}

/* The loop advances a whole group. The merge needs each shorter distance. */
static void emit_clmul_constants(const struct gen *g)
{
    for (unsigned int i = 1; i <= CLMUL_BLOCKS; i++) {
        unsigned int bits = 128 * i;
        emit(g->rust ? "const K%u: u128 = %s;\n" : "const ${name}_v128 k%u = %s;\n",
             bits, clmul_constants(g, bits));
    }
}

/*
 * Each remaining block is one group ahead of the oldest lane. Fold it
 * there and rotate so the merge still sees the lanes in message order.
 * A partial group visits each lane at most once. Explicit assignments
 * let rustc keep the lanes in registers where rotate_left can spill them.
 */
static void emit_clmul_remainder(const struct gen *g)
{
    unsigned int b = CLMUL_BLOCKS;

    if (b == 1) return;
    emit(g->rust ? "// Fold each remaining block into the oldest lane.\n" :
                   "/* Fold each remaining block into the oldest lane. */\n");
    for (unsigned int i = 0; i + 1 < b; i++) {
        unsigned int offset = 16 * i;
        if (g->rust) {
            emit("if tail.len() >= %u {\n"
                     "let next = advance(lanes[0], K%u) ^ block(&tail[%u..%u]);\n",
                 offset + 16, 128 * b, offset, offset + 16);
        } else {
            emit("if (n >= %u) {\n"
                     "${name}_v128 next = ${name}_v128_fold(a0, k%u, ${name}_v128_load(p%s));\n",
                 offset + 16, 128 * b, offset ? str(" + %u", offset) : "");
        }
        for (unsigned int j = 0; j + 1 < b; j++) {
            emit(g->rust ? "lanes[%u] = lanes[%u];\n" : "a%u = a%u;\n", j, j + 1);
        }
        emit(g->rust ? "lanes[%u] = next;\n" : "a%u = next;\n", b - 1);
        emit(    "}\n");
    }
    emit("\n");
}

/*
 * Distribute the serial fold over XOR. Each lane advances by the number of
 * blocks after it, so none of the products depends on another product.
 */
static void emit_clmul_merge(const struct gen *g)
{
    unsigned int b = CLMUL_BLOCKS;

    if (b == 1) return;
    emit(g->rust ? "// Advance the lanes independently, then combine them.\n" :
                   "/* Advance the lanes independently, then combine them. */\n");
    for (unsigned int i = 0; i + 1 < b; i++) {
        emit(g->rust ? "lanes[%u] = advance(lanes[%u], K%u);\n" :
                       "a%u = ${name}_v128_advance(a%u, k%u);\n",
             i, i, 128 * (b - i - 1));
    }
    /* Pairwise XOR also handles a group with an odd number of lanes. */
    for (unsigned int step = 1; step < b; step *= 2) {
        for (unsigned int i = 0; i + step < b; i += 2 * step) {
            if (g->rust) {
                emit("lanes[%u] ^= lanes[%u];\n", i, i + step);
            } else {
                emit("a%u = ${name}_v128_xor(a%u, a%u);\n", i, i, i + step);
            }
        }
    }
}

static void emit_load32(const struct gen *g)
{
    const struct model *m = &g->m;

    emit("/*\n"
         " * Read 4 bytes as a %s-endian value. Compilers turn this into a\n"
         " * single load, plus a byte swap on %s-endian machines.\n"
         " */\n", m->refin ? "little" : "big", m->refin ? "big" : "little");
    if (m->refin) {
        emit("static inline uint32_t ${name}_load32(const uint8_t *p)\n"
             "{\n"
                 "return (uint32_t)p[0] | (uint32_t)p[1] << 8 |\n"
                 "       (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;\n"
             "}\n\n");
    } else {
        emit("static inline uint32_t ${name}_load32(const uint8_t *p)\n"
             "{\n"
                 "return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |\n"
                 "       (uint32_t)p[2] << 8 | (uint32_t)p[3];\n"
             "}\n\n");
    }
}

/* name_clmul(): the same for every CPU, on the helpers above */
static void emit_clmul_function(const struct gen *g)
{
    unsigned int b = CLMUL_BLOCKS;
    unsigned int j;
    bool reverse_last = clmul_reverse_last(&g->m);
    bool ref = g->m.refin;
    bool little = ref || reverse_last;
    const char *shift = ref ? "<<" : ">>";

    emit("#ifdef ${NAME}_CLMUL\n");
    emit_load32(g);
    emit("/*\n"
         " * Process at least 4 bytes. XOR the running CRC into the input.\n"
         " * Keep the last 16 bytes of input available for a partial final fold.\n"
         " */\n"
         "${NAME}_CLMUL_TARGET static uint64_t ${name}_clmul(uint64_t c, const uint8_t *p, size_t n)\n"
         "{\n"
             "const uint8_t *end = p + n;\n"
             "size_t tail = n & 15;\n\n"
             "if (n <= 8) {\n"
                 "/* Merge overlapping loads into one zero-padded word. */\n"
                 "unsigned int pad = (unsigned int)(8 - n) * 8;\n"
                 "uint64_t first = ${name}_load32(p);\n"
                 "uint64_t last = ${name}_load32(p + (n - 4));\n"
                 "uint64_t word = %s;\n\n"
                 "word ^= c %s pad;\n",
                 ref ? "(first << pad) | (last << 32)" : "(first << (32 - pad)) | last", shift);
    if (g->tbits > 32) {
        emit(    "/* Keep the part of the CRC that extends past the input. */\n"
                 "uint64_t rest = (c %s 32) %s (32 - pad);\n", ref ? ">>" : "<<", ref ? ">>" : "<<");
    }
    emit(        "return ${name}_reduce(${name}_v128_make(%s), 1)%s;\n"
             "}\n"
             "if (n < 16) {\n"
                 "/* Keep the prefix from the first load and the full last word. */\n"
                 "unsigned int bits = (unsigned int)(n - 8) * 8;\n"
                 "uint64_t first = ${name}_load64(p) ^ c;\n"
                 "uint64_t last = ${name}_load64(p + (n - 8)) ^ (c %s bits);\n\n"
                 "first %s= 64 - bits;\n"
                 "return ${name}_reduce(${name}_v128_make(%s), 0);\n"
             "}\n\n", ref ? "word, 0" : "0, word", g->tbits > 32 ? " ^ rest" : "",
             ref ? ">>" : "<<", shift, ref ? "last, first" : "first, last");
    if (reverse_last) {
        emit("/* These constants shift whole bytes. Reverse only before reduction. */\n");
    }
    emit_clmul_constants(g);
    emit(    "${name}_v128 a0 = ${name}_v128_xor(${name}_v128_load(p), ${name}_v128_make(%s));\n",
             reverse_last ? "0, c >> 56" : g->m.refin ? "0, c" : "c, 0");
    emit(    "\nn -= tail;\n");
    if (b > 1) {
        emit("if (n < %u) {\n"
                 "for (size_t i = 16; i < n; i += 16) {\n"
                     "a0 = ${name}_v128_fold(a0, k128, ${name}_v128_load(p + i));\n"
                 "}\n"
             "} else {\n", 16 * b);
    }
    for (j = 1; j < b; j++) {
        emit(    "${name}_v128 a%u = ${name}_v128_load(p + %u);\n", j, 16 * j);
    }
    emit(        "\n"
                 "p += %u;\n"
                 "n -= %u;\n\n"
                 "/* %u blocks at a time, each multiplied forward over the %u that follow */\n"
                 "while (n >= %u) {\n", 16 * b, 16 * b, b, b, 16 * b);
    for (j = 0; j < b; j++) {
        emit(        "a%u = ${name}_v128_fold(a%u, k%u, ${name}_v128_load(p%s));\n",
                     j, j, 128 * b, j ? str(" + %u", 16 * j) : "");
        }
    emit(            "p += %u;\n"
                     "n -= %u;\n"
                 "}\n\n", 16 * b, 16 * b);
    emit_clmul_remainder(g);
    emit_clmul_merge(g);
    if (b > 1) emit("}\n");
    emit(    "\nif (tail) {\n"
                 "/* Advance the first tail bytes and replace the overlap in the last load. */\n"
                 "static const uint8_t masks[48] = {\n"
                     "128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128,\n"
                     "0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,\n"
                     "128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128\n"
                 "};\n\n"
                 "a0 = ${name}_v128_tail(a0, ${name}_v128_load(end - 16), k128,\n"
                 "                    masks + %s, masks + %s);\n"
             "}\n"
             "return ${name}_reduce(%s, 0);\n"
         "}\n"
         "#endif\n\n", little ? "tail" : "32 - tail", little ? "16 + tail" : "16 - tail",
         reverse_last ? str("${name}_v128_reverse(a0)") : "a0");
}

static reg_t init_register(const struct gen *g)
{
    const struct model *m = &g->m;

    return m->refin ? reflect(m->init, m->width) : m->init << g->shift;
}

static void emit_final_body(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int t = g->tbits;
    bool shift = g->shift && !m->refin;
    const char *e;

    if (m->refin != m->refout) {
        /* Bit-reverse all tbits bits of the register */
        static const reg_t masks[] = {
            0x5555555555555555, 0x3333333333333333, 0x0f0f0f0f0f0f0f0f,
            0x00ff00ff00ff00ff, 0x0000ffff0000ffff, 0x00000000ffffffff
        };
        unsigned int s, i;

        emit("/* Reflect the register, since refin != refout */\n");
        for (s = 1, i = 0; s < t; s *= 2, i++) {
            const char *mask = rconst(g, masks[i] & g->tmask);
            e = str("((crc >> %u) & %s) | ((crc & %s) << %u)", s, mask, mask, s);
            emit("crc = %s;\n", cast(g, e));
        }
        /* The reflected register is aligned the other way */
        shift = g->shift && m->refin;
    }

    if (shift && m->xorout) {
        emit("return %s;\n", cast(g, str("(crc >> %u) ^ %s", g->shift, rconst(g, m->xorout))));
    } else if (shift) {
        emit("return %s;\n", cast(g, str("crc >> %u", g->shift)));
    } else if (m->xorout) {
        emit("return %s;\n", cast(g, str("crc ^ %s", rconst(g, m->xorout))));
    } else {
        emit("return crc;\n");
    }
}

static void emit_notice(void)
{
    emit(" * Code generated with universal_crc version " VERSION " by " AUTHOR "\n"
         " * https://www.mcgougan.se/universal_crc\n"
         " *\n"
         " * This generated code is free to use, copy, modify and distribute for\n"
         " * any purpose, without conditions. It is provided as is, without\n"
         " * warranty of any kind.\n");
}

static void emit_header_comment(const struct gen *g)
{
    const struct model *m = &g->m;
    const struct catalogue_entry *e = match_model(m);
    unsigned int digits = (m->width + 3) / 4;
    size_t i;

    emit("/*\n * ${name}.%s\n *\n", g->rust ? "rs" : "h");
    if (e) {
        emit(" * %s", e->name);
        if (*e->aliases) {
            const char *a;
            emit(", also known as ");
            for (a = e->aliases; *a; a++) {
                emit(*a == ',' ? ", " : "%c", *a);
            }
        }
        emit("\n *\n");
    }
    emit_notice();
    emit(" *\n"
         " * Command line:\n");
    emit(" *   %s\n *\n", g->command);
    emit(" * CRC parameters, as named in the CRC catalogue\n"
         " * (https://reveng.sourceforge.io/crc-catalogue/):\n");
    emit(" *   width    %u\n", m->width);
    emit(" *   poly     %s\n", hex(m->poly, digits));
    emit(" *   init     %s\n", hex(m->init, digits));
    emit(" *   refin    %s\n", m->refin ? "true" : "false");
    emit(" *   refout   %s\n", m->refout ? "true" : "false");
    emit(" *   xorout   %s\n", hex(m->xorout, digits));
    emit(" *   check    %s (the CRC of the ASCII string \"123456789\")\n",
         hex(crc_check(m), digits));
    emit(" *   residue  %s\n *\n", hex(crc_residue(m), digits));
    for (i = 0; i < ALGORITHM_COUNT; i++) {
        if (algorithms[i].algo == g->algo) {
            emit(" * Algorithm: %s, %s\n *\n", algorithms[i].name, algorithms[i].description);
        }
    }
    if (g->algo == ALGO_XOR_FOLD) {
        if (g->fold.kind != FOLD_NONE) {
            emit(" * XOR folding starts at %u bytes on x86-64 with AVX2, SSSE3 and PCLMULQDQ.\n",
                 g->fold.cutoff);
        } else {
            emit(" * No XOR schedule selected for this polynomial. Uses clmul.\n");
        }
        emit(" *\n");
    }
    if (g->rust) {
        if (uses_clmul(g)) {
            emit(" * Rust selects acceleration at compile time. Enable pclmulqdq on x86-64\n"
                 " * or aes on ARM64. Other targets use the interleaved implementation.\n");
            emit(" * On x86-64, ssse3 speeds up partial blocks%s.\n",
                 !m->refin && m->width > 8 ? " and byte reversal" : "");
            emit(" *\n");
        }
        emit(" * Use calc(data) or pass the state from init() through update() or next()\n"
             " * and call finalize(state) once. All functions use core only.\n"
             " */\n\n");
        return;
    }
    emit(" * Usage, all at once:\n"
         " *   ${type} crc = ${name}_calc(data, len);\n"
         " *\n"
         " * or in pieces:\n"
         " *   ${type} crc = ${name}_init();\n"
         " *   crc = ${name}_update(crc, data1, len1);\n"
         " *   crc = ${name}_update(crc, data2, len2);\n"
         " *   crc = ${name}_final(crc);\n"
         " *\n"
         " * The values between ${name}_init() and ${name}_final() are internal state, not\n"
         " * CRC values. ${name}_next() adds a single byte.\n"
         " */\n\n");
}

static void emit_include(const struct gen *g)
{
    if (g->stdout_mode) {
        /* Lets the concatenated output compile as a single file */
        emit("#ifndef ${NAME}_H\n#include \"${name}.h\"\n#endif\n");
    } else {
        emit("#include \"${name}.h\"\n");
    }
}

static void emit_header(const struct gen *g)
{
    emit_header_comment(g);
    emit("#ifndef ${NAME}_H\n#define ${NAME}_H\n\n");
    emit("#include <stddef.h>\n#include <stdint.h>\n\n");
    emit("#ifdef __cplusplus\nextern \"C\" {\n#endif\n\n");

    if (table_size(g)) {
        emit("extern const ${table_type} ${table}[%u];\n\n", table_size(g));
    }

    if (g->shift && !g->m.refin) {
        emit("/* Start a CRC calculation; the register is the top %u bits of the value */\n",
             g->m.width);
    } else {
        emit("/* Start a CRC calculation */\n");
    }
    emit("static inline ${type} ${name}_init(void)\n{\n");
    emit(    "return %s;\n"
         "}\n\n", rconst(g, init_register(g)));

    emit("/* Add one byte */\n");
    emit("static inline ${type} ${name}_next(${type} crc, uint8_t byte)\n{\n");
    emit_next_body(g);
    emit("}\n\n");

    emit("/* Add len bytes */\n");
    emit("${type} ${name}_update(${type} crc, const void *data, size_t len);\n\n");

    emit("/* Finish the calculation; returns the CRC */\n");
    emit("static inline ${type} ${name}_final(${type} crc)\n{\n");
    emit_final_body(g);
    emit("}\n\n");

    emit("/* The CRC of len bytes */\n");
    emit("${type} ${name}_calc(const void *data, size_t len);\n\n");

    emit("#ifdef __cplusplus\n}\n#endif\n\n#endif /* ${NAME}_H */\n");
}

static void emit_byte_tail(void)
{
    emit("while (len > 0) {\n"
             "crc = ${name}_next(crc, *p++);\n"
             "len--;\n"
         "}\n");
}

static void emit_xor_fold(const struct gen *g);

static void emit_source(const struct gen *g)
{
    /*
     * The word algorithm reads 32-bit words, except for registers of 8 bits
     * or less, where indexing with the single bytes is faster
     */
    bool word = g->algo == ALGO_WORD && g->tbits > 8;
    bool bytes4 = g->algo == ALGO_WORD && g->tbits == 8;
    bool interleaved = g->algo == ALGO_INTERLEAVED || uses_clmul(g);
    bool clmul = uses_clmul(g);
    bool fold = g->fold.kind != FOLD_NONE;

    emit("/*\n * ${name}.c\n");
    if (!g->stdout_mode) {
        emit(" *\n");
        emit_notice();
    }
    emit(" */\n\n");
    emit_include(g);
    emit("\n");

    if (table_size(g)) {
        emit_table_parts(g, 0, table_layout(g).parts);
        emit("\n");
    }

    if (word) {
        emit("#if defined(__GNUC__)\n"
             "#define ${NAME}_ALIGNED4(p) ((const uint8_t *)__builtin_assume_aligned((p), 4))\n"
             "#else\n"
             "#define ${NAME}_ALIGNED4(p) (p)\n"
             "#endif\n\n");
        emit_load32(g);
        emit("/* Add 4 bytes, read with ${name}_load32() */\n");
        emit("static inline ${type} ${name}_next4(${type} crc, uint32_t w)\n{\n");
        emit_next4_word(g);
        emit("}\n\n");
    } else if (interleaved) {
        emit_interleaved_helpers(g);
        if (clmul) {
            emit_clmul_helpers(g);
            emit_clmul_function(g);
            emit_xor_fold(g);
        }
    } else if (bytes4) {
        emit("/* Add 4 bytes */\n");
        emit("static inline ${type} ${name}_next4(${type} crc, const uint8_t *p)\n{\n");
        emit_next4_bytes();
        emit("}\n\n");
    }

    if (clmul) {
        /* Keep the fallback's register saves out of the accelerated path. */
        emit("static ${type} ${name}_fallback(${type} crc, const uint8_t *p, size_t len)\n"
             "{\n");
        emit_interleaved_loop(g);
        emit_byte_tail();
        emit(    "return crc;\n"
             "}\n\n");
    }

    /*
     * With two hardware paths GCC can inline the table fallback into
     * update and call update from calc. Share the dispatch instead so
     * both entry points can reach CLMUL without another call or spills.
     */
    emit("%s${type} ${name}_%s(${type} crc, const void *data, size_t len)\n"
         "{\n"
             "const uint8_t *p = (const uint8_t *)data;\n\n",
         fold ? "static inline " : "", fold ? "dispatch" : "update");
    if (word) {
        emit("/* Single bytes until p is aligned for 32-bit reads */\n"
             "while (len > 0 && ((uintptr_t)p & 3) != 0) {\n"
                 "crc = ${name}_next(crc, *p++);\n"
                 "len--;\n"
             "}\n"
             "while (len >= 4) {\n"
                 "crc = ${name}_next4(crc, ${name}_load32(${NAME}_ALIGNED4(p)));\n"
                 "p += 4;\n"
                 "len -= 4;\n"
             "}\n");
    } else if (bytes4) {
        emit("while (len >= 4) {\n"
                 "crc = ${name}_next4(crc, p);\n"
                 "p += 4;\n"
                 "len -= 4;\n"
             "}\n");
    } else if (clmul) {
        emit("if (len >= 4) {\n"
                 "#ifdef ${NAME}_CLMUL\n");
        if (fold) {
            emit(    "#ifdef __x86_64__\n"
                     "if (__builtin_expect(${name}_have_clmul(), 1))\n"
                     "#else\n"
                     "if (${name}_have_clmul())\n"
                     "#endif\n"
                     "{\n"
                         "#ifdef __x86_64__\n"
                         "if (__builtin_expect(len >= %u, 0) && __builtin_cpu_supports(\"avx2\")) {\n"
                             "return %s;\n"
                         "}\n"
                         "#endif\n", g->fold.cutoff,
                 crc_from_word(g, str("${name}_xor_fold(%s, p, len)", crc_to_word(g))));
        } else {
            emit(    "if (${name}_have_clmul()) {\n");
        }
        emit(        "return %s;\n"
                 "}\n"
                 "#endif\n"
                 "return ${name}_fallback(crc, p, len);\n"
             "}\n", crc_from_word(g, str("${name}_clmul(%s, p, len)", crc_to_word(g))));
    } else if (interleaved) {
        emit_interleaved_loop(g);
    }
    if (word || bytes4 || interleaved) {
        emit_byte_tail();
    } else {
        emit("for (size_t i = 0; i < len; i++) {\n"
                 "crc = ${name}_next(crc, p[i]);\n"
             "}\n");
    }
    emit(    "return crc;\n"
         "}\n\n");

    if (fold) {
        emit("${type} ${name}_update(${type} crc, const void *data, size_t len)\n"
             "{\n"
                 "return ${name}_dispatch(crc, data, len);\n"
             "}\n\n");
    }
    emit("${type} ${name}_calc(const void *data, size_t len)\n"
         "{\n"
             "return ${name}_final(${name}_%s(${name}_init(), data, len));\n"
         "}\n", fold ? "dispatch" : "update");
}

/* Deterministic pseudo-random bytes for the test data (splitmix64) */
static uint64_t random_next(uint64_t *state)
{
    uint64_t z = (*state += 0x9e3779b97f4a7c15);

    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9;
    z = (z ^ (z >> 27)) * 0x94d049bb133111eb;
    return z ^ (z >> 31);
}

#define TEST_OFFSETS 8
#define TEST_INTERLEAVED_LENGTHS(interleave) (4 * 8 * (interleave) + 9)
#define TEST_CLMUL_LENGTHS (5 * 16 * CLMUL_BLOCKS)
#define TEST_MAX_LENGTHS (TEST_INTERLEAVED_LENGTHS(8) > TEST_CLMUL_LENGTHS ? \
                          TEST_INTERLEAVED_LENGTHS(8) : TEST_CLMUL_LENGTHS)

/*
 * The lengths tested: 0 to 72 bytes; for the interleaved algorithm, enough
 * for the alignment, three groups and a tail; for clmul, enough for three
 * rounds of blocks, remaining blocks and a tail, and the interleaved code
 */
static unsigned int test_lengths(const struct gen *g)
{
    unsigned int interleaved = TEST_INTERLEAVED_LENGTHS(g->interleave);
    unsigned int clmul = TEST_CLMUL_LENGTHS;

    switch (g->algo) {
    case ALGO_INTERLEAVED:
        return interleaved;
    case ALGO_XOR_FOLD:
    case ALGO_CLMUL:
        return interleaved > clmul ? interleaved : clmul;
    default:
        return 73;
    }
}

static void test_data(const struct model *m, uint8_t *data, unsigned int size)
{
    uint64_t state = m->width ^ m->poly * 3 ^ m->init * 5 ^ m->xorout * 7 ^
                     (uint64_t)m->refin << 62 ^ (uint64_t)m->refout << 63;
    unsigned int i;

    for (i = 0; i < size; i++) {
        data[i] = (uint8_t)random_next(&state);
    }
}

static void emit_test_vectors(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int lengths = test_lengths(g);
    unsigned int size = TEST_OFFSETS + lengths;
    uint8_t data[TEST_OFFSETS + TEST_MAX_LENGTHS];
    reg_t values[TEST_OFFSETS + TEST_MAX_LENGTHS];
    unsigned int digits = (m->width + 3) / 4;
    unsigned int i, off, len;

    test_data(m, data, size);
    for (i = 0; i < size; i++) {
        values[i] = data[i];
    }

    if (g->rust) {
        emit("#[rustfmt::skip]\nstatic DATA: [u8; %u] = [\n", size);
    } else {
        emit("static const uint8_t test_data[%u] = {\n", size);
    }
    emit_values(values, size, 2, false);
    if (g->rust) {
        emit("];\n\n#[rustfmt::skip]\nstatic EXPECTED: [[${type}; %u]; %u] = [\n", lengths, TEST_OFFSETS);
    } else {
        emit("};\n\n/* CRC of test_data[offset] to test_data[offset + length - 1] */\n");
        emit("static const ${type} expected[%u][%u] = {\n", TEST_OFFSETS, lengths);
    }
    for (off = 0; off < TEST_OFFSETS; off++) {
        for (len = 0; len < lengths; len++) {
            values[len] = crc_reference(m, data + off, len);
        }
        emit(g->rust ? "[\n" : "{\n");
        emit_values(values, lengths, digits, false);
        emit(g->rust ? "]%s\n" : "}%s\n", off + 1 < TEST_OFFSETS ? "," : "");
    }
    emit(g->rust ? "];\n\n" : "};\n\n");
}

/* Exercise the long-input kernel without embedding another large vector. */
static void emit_fold_test(const struct gen *g)
{
    if (g->fold.kind == FOLD_NONE) return;
    unsigned int len = g->fold.cutoff + 519;
    uint8_t *data = malloc(len);
    if (!data) fail("out of memory");
    for (unsigned int i = 0; i < len; i++) {
        data[i] = (uint8_t)(i ^ (i >> 7));
    }
    const char *want = hex(crc_reference(&g->m, data, len), (g->m.width + 3) / 4);
    free(data);

    if (g->rust) {
        emit("#[test]\n"
             "fn long_input() {\n"
                 "let mut data = [0u8; %u];\n"
                 "for (i, b) in data.iter_mut().enumerate() {\n"
                     "*b = (i ^ (i >> 7)) as u8;\n"
                 "}\n"
                 "assert_eq!(calc(&data), %s);\n"
             "}\n\n", len, want);
    } else {
        /* Some 16-bit targets limit individual objects to PTRDIFF_MAX bytes. */
        emit("#if PTRDIFF_MAX >= %u\n"
             "static uint8_t data[%u];\n"
             "for (size_t i = 0; i < sizeof(data); i++) {\n"
                 "data[i] = (uint8_t)(i ^ (i >> 7));\n"
             "}\n"
             "test(${name}_calc(data, sizeof(data)) == %s, \"long input\", 0, sizeof(data));\n"
             "#endif\n\n", len, len, want);
    }
}

static void emit_test(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int lengths = test_lengths(g);
    unsigned int digits = (m->width + 3) / 4;

    emit("/*\n * ${name}_test.c - checks ${name}.c against the reference implementation\n"
         " * in universal_crc\n");
    if (!g->stdout_mode) {
        emit(" *\n");
        emit_notice();
    }
    emit(" */\n\n");
    emit("#include <stdio.h>\n\n");
    emit_include(g);
    emit("\n");

    emit_test_vectors(g);

    emit("static int errors;\n\n"
         "static void test(int ok, const char *what, size_t offset, size_t length)\n"
         "{\n"
             "if (!ok && errors++ < 10) {\n"
                 "printf(\"FAIL: %%s, offset %%u, length %%u\\n\",\n"
                 "       what, (unsigned int)offset, (unsigned int)length);\n"
             "}\n"
         "}\n\n");

    emit("int main(void)\n"
         "{\n");
    emit_fold_test(g);
    emit(    "test(${name}_calc(\"123456789\", 9) == %s, \"check value\", 0, 9);\n\n"
             "for (size_t offset = 0; offset < %u; offset++) {\n"
                 "for (size_t length = 0; length < %u; length++) {\n"
                     "const uint8_t *p = test_data + offset;\n"
                     "${type} want = expected[offset][length];\n"
                     "${type} crc;\n\n"
                     "test(${name}_calc(p, length) == want, \"calc\", offset, length);\n\n"
                     "crc = ${name}_init();\n"
                     "for (size_t i = 0; i < length; i++) {\n"
                         "crc = ${name}_next(crc, p[i]);\n"
                     "}\n"
                     "test(${name}_final(crc) == want, \"next\", offset, length);\n\n"
                     "for (size_t cut = 0; cut <= length; cut++) {\n"
                         "crc = ${name}_update(${name}_init(), p, cut);\n"
                         "crc = ${name}_update(crc, p + cut, length - cut);\n"
                         "test(${name}_final(crc) == want, \"update in two parts\",\n"
                         "     offset, length);\n"
                     "}\n"
                 "}\n"
             "}\n\n"
             "printf(errors ? \"FAIL\\n\" : \"OK\\n\");\n"
             "return errors ? 1 : 0;\n"
         "}\n", hex(crc_check(m), digits), TEST_OFFSETS, lengths);
}

/*
 * Rust modules. The register layout, tables, folding constants and reference
 * results are shared with C. The module supplies the namespace for the API.
 */
static void emit_rust_next(const struct gen *g)
{
    bool right = g->m.refin;
    unsigned int t = g->tbits;
    const char *op = right ? ">>" : "<<";
    const char *poly = rconst(g, right ? reflect(g->m.poly, g->m.width) : g->m.poly << g->shift);

    emit("/// Add one byte to the running state.\n"
         "#[inline]\n"
         "pub const fn next(crc: ${type}, byte: u8) -> ${type} {\n");
    emit(g->algo == ALGO_BITWISE ? "let mut crc = crc ^ " : "let x = crc ^ ");
    if (t == 8) {
        emit("byte;\n");
    } else if (right) {
        emit("byte as ${type};\n");
    } else {
        emit("((byte as ${type}) << %u);\n", t - 8);
    }
    switch (g->algo) {
    case ALGO_BITWISE:
        emit("let mut i = 0;\n"
             "while i < 8 {\n"
                 "let bit = crc & %s;\n"
                 "let feedback = if bit != 0 { %s } else { 0 };\n"
                 "crc = (crc %s 1) ^ feedback;\n"
                 "i += 1;\n"
             "}\n"
             "crc\n", right ? "1" : rconst(g, (reg_t)1 << (t - 1)), poly, op);
        break;
    case ALGO_NIBBLE:
        for (unsigned int i = 0; i < 2; i++) {
            emit("%s(x %s 4) ^ TABLE[(%s) as usize]%s\n", i ? "" : "let x = ", op,
                 right ? "x & 15" : str("x >> %u", t - 4), i ? "" : ";");
        }
        break;
    case ALGO_NIBBLE2:
        if (t > 8) emit("(x %s 8) ^ ", op);
        emit("TABLE[(%s) as usize] ^ TABLE[16 + (%s) as usize]\n",
             right ? "(x >> 4) & 15" : t == 8 ? "x & 15" : str("(x >> %u) & 15", t - 8),
             right ? "x & 15" : str("x >> %u", t - 4));
        break;
    default:
        if (t == 8) {
            emit("TABLE[x as usize]\n");
        } else {
            emit("(x %s 8) ^ TABLE[(%s) as usize]\n", op,
                 right ? "x & 255" : str("x >> %u", t - 8));
        }
    }
    emit("}\n\n");
}

/* Split the input word in message order, so each table index fits in a byte. */
static void emit_rust_word(const struct gen *g, unsigned int bytes, unsigned int part)
{
    const char *endian = g->m.refin ? "le" : "be";
    unsigned int shift = !g->m.refin && bytes == 8 ? 64 - g->tbits : 0;
    unsigned int i;

    emit("#[inline]\n"
         "fn %s(x: u%u) -> %s {\n",
         part ? "word_skip" : "word", bytes * 8, bytes == 8 ? "u64" : g->crc_type);
    bool split = uses_clmul(g) && !part;
    if (part || split) {
        emit_table_parts(g, part ? part : 1, part ? 8 : 7);
        emit("\n");
    }
    emit(    "let b = x.to_%s_bytes();\n", endian);
    if (bytes == 8 && g->tbits < 64) emit("let crc = ");
    for (i = 0; i < bytes; i++) {
        unsigned int base = (bytes - i - 1) * 256;
        const char *table = split && base ? "WORDS" : "TABLE";
        if (split && base) base -= 256;
        emit("%s%s[%sb[%u] as usize]%s\n", i ? "\t^ " : "", table,
             base ? str("%u + ", base) : "", i, i + 1 < bytes ? "" :
             bytes == 8 && g->tbits < 64 ? ";" : "");
    }
    if (bytes == 8 && g->tbits < 64) {
        emit("%s\n", shift ? str("(crc as u64) << %u", shift) : "crc as u64");
    }
    emit("}\n\n");
}

/* Compile-time dispatch keeps the generated module usable without std. */
#define RUST_X86(i) i "target_arch = \"x86_64\",\n" i "target_feature = \"pclmulqdq\",\n" \
                    i "target_feature = \"sse2\"\n"
#define RUST_ARM(i) i "target_arch = \"aarch64\",\n" i "target_feature = \"aes\",\n" \
                    i "target_feature = \"neon\"\n"
#define RUST_FEATURES "any(\n\tall(\n" RUST_X86("\t\t") "\t),\n\tall(\n" RUST_ARM("\t\t") "\t)\n)"
#define RUST_CLMUL "#[cfg(" RUST_FEATURES ")]\n"
#define RUST_NO_CLMUL "#[cfg(not(" RUST_FEATURES "))]\n"

static void emit_rust_interleaved(const struct gen *g)
{
    unsigned int n = g->interleave;
    unsigned int group = n * 8;

    if (n > 1) {
        emit("let data = {\n"
                 "let mut data = data;\n"
                 "if data.len() >= %u {\n"
                     "let mut lanes = [0u64; %u];\n"
                     "lanes[0] = c;\n"
                     "while data.len() >= %u {\n"
                         "let (group, rest) = data.split_at(%u);\n"
                         "for (lane, bytes) in lanes.iter_mut().zip(group.chunks_exact(8)) {\n"
                             "*lane = word_skip(*lane ^ load(bytes));\n"
                         "}\n"
                         "data = rest;\n"
                     "}\n"
                     "let (last, rest) = data.split_at(%u);\n"
                     "c = 0;\n"
                     "for (lane, bytes) in lanes.iter().zip(last.chunks_exact(8)) {\n"
                         "c = word(c ^ *lane ^ load(bytes));\n"
                     "}\n"
                     "data = rest;\n"
                 "}\n"
                 "data\n"
             "};\n", group * 2, n, group * 2, group, group);
    }
    emit("let mut words = data.chunks_exact(8);\n"
         "for bytes in &mut words {\n"
             "c = word(c ^ load(bytes));\n"
         "}\n");
}

static void emit_rust_block(bool little)
{
    if (!little) {
        emit("#[cfg(target_arch = \"x86_64\")]\n"
             "#[inline]\n"
             "fn block(bytes: &[u8]) -> u128 {\n"
                 "use core::arch::x86_64::*;\n"
                 "let b: [u8; 16] = bytes.try_into().unwrap();\n"
                 "// Swap bytes, then halfwords, then reverse the four words.\n"
                 "// With SSSE3, LLVM can combine these into one byte shuffle.\n"
                 "// SAFETY: cfg above requires SSE2. All bit patterns are valid.\n"
                 "unsafe {\n"
                     "let x = core::mem::transmute::<[u8; 16], __m128i>(b);\n"
                     "let x = _mm_or_si128(_mm_slli_epi16::<8>(x), _mm_srli_epi16::<8>(x));\n"
                     "let x = _mm_or_si128(_mm_slli_epi32::<16>(x), _mm_srli_epi32::<16>(x));\n"
                     "core::mem::transmute::<__m128i, u128>(_mm_shuffle_epi32::<0x1b>(x))\n"
                 "}\n"
             "}\n\n"
             "#[cfg(target_arch = \"aarch64\")]\n");
    }
    emit("#[inline]\n"
         "fn block(bytes: &[u8]) -> u128 {\n"
             "u128::from_%s_bytes(bytes.try_into().unwrap())\n"
         "}\n\n", little ? "le" : "be");
}

static void emit_rust_clmul_tail(bool little)
{
    emit("\n// Advance the first few bytes and replace the overlap in the last load.\n"
         "let tail = data.len() & 15;\n"
         "if tail != 0 {\n"
             "let last = block(&data[data.len() - 16..]);\n"
             "#[cfg(all(target_arch = \"x86_64\", target_feature = \"ssse3\"))]\n"
             "let (head, rest) = {\n"
                 "use core::arch::x86_64::*;\n"
                 "use core::mem::transmute;\n"
                 "// A high bit in a shuffle index selects zero.\n"
                 "const MASKS: [[u8; 16]; 3] = [\n"
                     "[128; 16],\n"
                     "[0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15],\n"
                     "[128; 16],\n"
                 "];\n"
                 "// SAFETY: SSSE3 is enabled. With tail in 1..=15 both 16-byte\n"
                 "// loads fit in MASKS. All u128 and __m128i bit patterns are valid.\n"
                 "unsafe {\n"
                     "let p = MASKS.as_ptr().cast::<u8>();\n"
                     "let first = _mm_loadu_si128(p.add(%s).cast());\n"
                     "let mask = _mm_loadu_si128(p.add(%s).cast());\n"
                     "let a = transmute::<u128, __m128i>(x);\n"
                     "let last = transmute::<u128, __m128i>(last);\n"
                     "let head = _mm_shuffle_epi8(a, first);\n"
                     "let end = _mm_shuffle_epi8(a, mask);\n"
                     "let keep = _mm_cmpgt_epi8(_mm_setzero_si128(), mask);\n"
                     "let rest = _mm_or_si128(end, _mm_and_si128(last, keep));\n"
                     "(\n"
                         "\ttransmute::<__m128i, u128>(head),\n"
                         "\ttransmute::<__m128i, u128>(rest),\n"
                     ")\n"
                 "}\n"
             "};\n"
             "#[cfg(not(all(target_arch = \"x86_64\", target_feature = \"ssse3\")))]\n"
             "let (head, rest) = {\n"
                 "let bits = tail * 8;\n"
                 "let head = x %s (128 - bits);\n"
                 "let rest = (x %s bits) | (last & (u128::MAX %s (128 - bits)));\n"
                 "(head, rest)\n"
             "};\n"
             "x = advance(head, K128) ^ rest;\n"
         "}\n\n", little ? "tail" : "32 - tail", little ? "16 + tail" : "16 - tail",
         little ? "<<" : ">>", little ? ">>" : "<<", little ? "<<" : ">>");
}

static void emit_rust_clmul(const struct gen *g)
{
    unsigned int b = CLMUL_BLOCKS;
    struct reduction r = clmul_reduction(&g->m);
    bool ref = g->m.refin;
    bool reverse_last = clmul_reverse_last(&g->m);
    bool little = ref || reverse_last;

    emit(RUST_CLMUL
         "fn update_blocks(c: u64, data: &[u8]) -> (u64, &[u8]) {\n");
    emit_rust_block(little);
    emit(    "#[cfg(all(\n" RUST_X86("\t") "))]\n"
             "#[inline]\n"
             "fn mul<const SELECT: i32>(x: u128, k: u128) -> u128 {\n"
                 "use core::arch::x86_64::*;\n"
                 "// SAFETY: cfg above requires both SSE2 and PCLMULQDQ.\n"
                 "// Both types hold 128 bits with no padding or invalid bit patterns.\n"
                 "unsafe {\n"
                     "let a = core::mem::transmute::<u128, __m128i>(x);\n"
                     "let b = core::mem::transmute::<u128, __m128i>(k);\n"
                     "core::mem::transmute::<__m128i, u128>(_mm_clmulepi64_si128::<SELECT>(a, b))\n"
                 "}\n"
             "}\n\n"
             "#[cfg(all(\n" RUST_ARM("\t") "))]\n"
             "#[inline]\n"
             "fn mul<const SELECT: i32>(x: u128, k: u128) -> u128 {\n"
                 "use core::arch::aarch64::vmull_p64;\n"
                 "// SAFETY: cfg above requires NEON and AES (including PMULL).\n"
                 "let a = (x >> ((SELECT & 1) * 64)) as u64;\n"
                 "let b = (k >> ((SELECT >> 4) * 64)) as u64;\n"
                 "unsafe { vmull_p64(a, b) }\n"
             "}\n\n"
             "#[inline]\n"
             "fn advance(x: u128, k: u128) -> u128 {\n"
                 "mul::<0x00>(x, k) ^ mul::<0x11>(x, k)\n"
             "}\n\n");
    emit(    "// Barrett reduction. A single word needs only one reciprocal product.\n"
             "#[inline]\n"
             "fn reduce(x: u128, single_word: bool) -> u64 {\n"
                 "const INV: u128 = 0x%016" PRIx64 "%016" PRIx64 ";\n"
                 "const POLY: u128 = 0x%016" PRIx64 ";\n", r.hi, r.lo, r.poly);
    if (ref) {
        emit(    "let mut q = mul::<0x01>(x, INV);\n"
                 "if !single_word {\n"
                     "q ^= mul::<0x10>(x, INV) ^ (mul::<0x00>(x, INV) >> 64);\n"
                 "}\n"
                 "(mul::<0x00>(q, POLY) >> 64) as u64%s\n", r.top ? " ^ q as u64" : "");
    } else {
        emit(    "let mut cross = mul::<0x10>(x, INV);\n"
                 "let mut q = x;\n"
                 "if !single_word {\n"
                     "cross ^= mul::<0x01>(x, INV);\n"
                     "q ^= mul::<0x11>(x, INV);\n"
                 "}\n"
                 "q ^= cross >> 64;\n"
                 "mul::<0x00>(q, POLY) as u64\n");
    }
    emit(    "}\n\n"
             "let n = data.len();\n"
             "if n < 16 {\n"
                 "if n > 8 {\n"
                     "// Keep the prefix from the first load and the full last word.\n"
                     "let bits = (n - 8) * 8;\n"
                     "let first = u64::from_%s_bytes(data[..8].try_into().unwrap()) ^ c;\n"
                     "let last = u64::from_%s_bytes(data[n - 8..].try_into().unwrap()) ^ (c %s bits);\n"
                     "let first = first %s (64 - bits);\n"
                     "let x = ((%s as u128) << 64) | %s as u128;\n"
                     "return (reduce(x, false), &[]);\n"
                 "}\n", ref ? "le" : "be", ref ? "le" : "be", ref ? ">>" : "<<",
             ref ? "<<" : ">>", ref ? "last" : "first", ref ? "first" : "last");
    emit(        "// Merge overlapping loads into one zero-padded word.\n"
                 "let pad = (8 - n) * 8;\n"
                 "let first = u32::from_%s_bytes(data[..4].try_into().unwrap()) as u64;\n"
                 "let last = u32::from_%s_bytes(data[n - 4..].try_into().unwrap()) as u64;\n"
                 "let word = %s;\n"
                 "let word = (word ^ (c %s pad)) as u128;\n",
                 ref ? "le" : "be", ref ? "le" : "be",
                 ref ? "(first << pad) | (last << 32)" : "(first << (32 - pad)) | last", ref ? "<<" : ">>");
    if (g->tbits > 32) {
        emit(    "// Keep the part of the CRC that extends past the input.\n"
                 "let rest = (c %s 32) %s (32 - pad);\n", ref ? ">>" : "<<", ref ? ">>" : "<<");
    }
    emit(        "return (reduce(%s, true)%s, &[]);\n"
             "}\n\n", ref ? "word << 64" : "word", g->tbits > 32 ? " ^ rest" : "");
    if (reverse_last) {
        emit("// These constants shift whole bytes. Reverse only before reduction.\n");
    }
    emit_clmul_constants(g);
    emit(    "let seed = %s;\n", reverse_last ? "(c >> 56) as u128" :
             ref ? "c as u128" : "(c as u128) << 64");
    if (b > 1) {
        emit("let mut x = if data.len() < %u {\n"
                 "let mut x = seed ^ block(&data[..16]);\n"
                 "for bytes in data[16..].chunks_exact(16) {\n"
                     "x = advance(x, K128) ^ block(bytes);\n"
                 "}\n"
                 "x\n"
             "} else {\n", 16 * b);
    }
    /* chunks_exact avoids division when the group size is a power of two. */
    bool power_of_two = (b & (b - 1)) == 0;
    emit(        "let (first, %stail) = data.split_at(%u);\n"
                 "let mut lanes = [0u128; %u];\n"
                 "lanes[0] = seed;\n"
                 "for (lane, bytes) in lanes.iter_mut().zip(first.chunks_exact(16)) {\n"
                     "*lane ^= block(bytes);\n"
                 "}\n", power_of_two ? "" : "mut ", b * 16, b);
    if (power_of_two) {
        emit(    "let mut groups = tail.chunks_exact(%u);\n"
                 "for group in &mut groups {\n", b * 16);
    } else {
        emit(    "while tail.len() >= %u {\n"
                     "let (group, rest) = tail.split_at(%u);\n"
                     "tail = rest;\n", b * 16, b * 16);
    }
    emit(            "for (lane, bytes) in lanes.iter_mut().zip(group.chunks_exact(16)) {\n"
                         "*lane = advance(*lane, K%u) ^ block(bytes);\n"
                     "}\n"
                 "}\n\n", 128 * b);
    if (power_of_two && b > 1) emit("let tail = groups.remainder();\n");
    emit_clmul_remainder(g);
    emit_clmul_merge(g);
    emit(b > 1 ? "lanes[0]\n};\n" : "let mut x = lanes[0];\n");
    emit_rust_clmul_tail(little);
    if (reverse_last) emit("let x = x.swap_bytes();\n");
    emit(    "(reduce(x, false), &[])\n"
         "}\n\n");
}

static bool shrink_sparse(const struct gen *g)
{
    return g->fold.kind == FOLD_SPARSE && g->fold.taps[0] == 16 &&
           g->m.width == 16 && (g->m.poly == 0x8005 || g->m.poly == 0x1021);
}

/*
 * Each step eliminates the oldest 32-byte coefficient. XOR it into
 * the positions of all interior taps. The constant term wraps around
 * to the oldest slot, where it is combined with the next input block.
 * Unroll one group so the compiler can allocate the state to registers.
 */
static void emit_sparse_steps(const struct gen *g, unsigned int steps)
{
    const struct fold_plan *f = &g->fold;
    unsigned int d = f->taps[0];
    const char *op = !g->rust && shrink_sparse(g) ? str("${name}_v256_xor") : "_mm256_xor_si256";

    for (unsigned int i = 0; i < steps; i++) {
        for (unsigned int j = 1; j < f->count - 1; j++) {
            unsigned int k = (i + d - f->taps[j]) % d;
            emit("a%u = %s(a%u, a%u);\n", k, op, k, i);
        }
        const char *ptr = str(g->rust ? "p.as_ptr().add(%u).cast()" : "(const void *)(p + %u)",
                              32 * i);
        emit("a%u = %s(a%u, _mm256_loadu_si256(%s));\n", i, op, i, ptr);
    }
    if (g->rust) {
        emit("p = &p[%u..];\n", 32 * steps);
    } else {
        emit("p += %u;\n"
             "n -= %u;\n", 32 * steps, 32 * steps);
    }
    if (steps < d) {
        for (unsigned int i = 0; i < steps; i++) {
            emit(g->rust ? "let old%u = a%u;\n" : "__m256i old%u = a%u;\n", i, i);
        }
        for (unsigned int i = 0; i < d - steps; i++) {
            emit("a%u = a%u;\n", i, i + steps);
        }
        for (unsigned int i = 0; i < steps; i++) {
            emit("a%u = old%u;\n", d - steps + i, i);
        }
    }
}

/*
 * For the two common degree-16 polynomials, halve the state twice
 * before handing it to CLMUL. A pair of coefficients fits a vector
 * at each scale. A delay of 2k + 1 needs the high half of vector
 * i - k - 1 and the low half of i - k. Only the first eight vectors
 * feed back. The last eight are the remainder.
 *
 * XMODEM uses delays 4, 11, 16. For ARC avoid the one-step dependency
 * by reducing modulo x^15 + x + 1 (delays 14, 15) and tracking the
 * missing x + 1 factor separately. Every elimination changes parity
 * by the parity of the coefficient. Restore it by adding a multiple
 * of the trinomial at the last scale.
 */
static void emit_sparse_halve(const struct gen *g, bool first, bool arc)
{
    const char *type = g->rust ? "let" : first ? "__m256i" : "__m128i";
    const char *op = first ? "_mm256_xor_si256" : "_mm_xor_si128";
    const char *zero = first ? "zero256" : "zero128";
    const char *v = first ? "b" : "r";
    unsigned int even = arc ? 7 : 2;
    unsigned int odd = arc ? 7 : 5;

    emit("%s %s = %s;\n", type, zero, first ? "_mm256_setzero_si256()" : "_mm_setzero_si128()");
    for (unsigned int i = 0; i < 16; i++) {
        const char *x = first ? str("a%u", i) :
            g->rust ? str("_mm256_extracti128_si256::<%u>(b%u)", i % 2, 8 + i / 2) :
                      str("_mm256_extracti128_si256(b%u, %u)", 8 + i / 2, i % 2);
        emit("%s %s%u = %s;\n", type, v, i, x);
        if (i >= even && i < even + 8) {
            emit("%s%s%u = %s(%s%u, %s%u);\n", g->rust ? "let " : "", v, i, op, v, i, v, i - even);
        }
        if (i >= odd && i <= odd + 8) {
            const char *lo = i == odd ? zero : str("%s%u", v, i - odd - 1);
            const char *hi = i == odd + 8 ? zero : str("%s%u", v, i - odd);
            const char *pair = first ?
                str(g->rust ? "_mm256_permute2x128_si256::<0x21>(%s, %s)" :
                              "_mm256_permute2x128_si256(%s, %s, 0x21)", lo, hi) :
                str(g->rust ? "_mm_alignr_epi8::<8>(%s, %s)" :
                              "_mm_alignr_epi8(%s, %s, 8)", hi, lo);
            emit("%s%s%u = %s(%s%u, %s);\n", g->rust ? "let " : "", v, i, op, v, i, pair);
        }
        if (!arc && i >= 8) {
            emit("%s%s%u = %s(%s%u, %s%u);\n", g->rust ? "let " : "", v, i, op, v, i, v, i - 8);
        }
    }
    if (arc) {
        const char *sum = first ? "parity" : "bits";
        emit("%s %s = %s0;\n", type, sum, v);
        for (unsigned int i = 1; i < 8; i++) {
            emit("%s%s = %s(%s, %s%u);\n", g->rust ? "let " : "", sum, op, sum, v, i);
        }
    }
}

/* The web generator also reads this description of the selected fold. */
static void emit_fold_info(const struct gen *g, unsigned int scratch)
{
    const struct fold_plan *f = &g->fold;
    const char *kind = f->kind == FOLD_PERIOD ? "periodic" :
                       f->kind == FOLD_SPARSE ? "sparse" : "mixed";

    emit("/*\n"
         " * XOR fold: %s, %u-byte scratch buffer\n"
         " * Powers of x^8: ", kind, scratch);
    if (f->kind == FOLD_PERIOD) {
        emit("%u, 0", f->period);
    } else {
        unsigned int scale = f->kind == FOLD_SPARSE ? 32 : 1;
        for (unsigned int i = 0; i < f->count; i++) {
            emit("%s%u", i ? ", " : "", scale * f->taps[i]);
        }
    }
    emit("\n */\n");
}

static void emit_fold_sparse(const struct gen *g)
{
    const struct fold_plan *f = &g->fold;
    unsigned int d = f->taps[0];
    unsigned int group = d * 32;
    unsigned int steps = d;
    bool arc = g->m.width == 16 && g->m.poly == 0x8005;
    bool shrink = shrink_sparse(g);
    unsigned int size = shrink ? 128 : group;
    unsigned int levels = shrink ? 3 : 2;

    if (g->rust) {
        emit("let (first, mut p) = data.split_at(%u);\n"
             "// SAFETY: cfg guarantees AVX2. Each group fits its input slice,\n"
             "// and the final stores fit the fixed-size prefix of tmp.\n"
             "unsafe {\n"
                 "let seed = _mm256_zextsi128_si256(_mm_cvtsi64_si128(%s as i64));\n",
             group, g->m.refin ? "c" : "c.swap_bytes()");
    } else {
        emit("__m256i seed = _mm256_zextsi128_si256(_mm_cvtsi64_si128((long long)%s));\n",
             g->m.refin ? "c" : "__builtin_bswap64(c)");
    }
    for (unsigned int i = 0; i < d; i++) {
        emit(g->rust ? "let mut a%u = _mm256_loadu_si256(first.as_ptr().add(%u).cast());\n" :
                       "__m256i a%u = _mm256_loadu_si256((const void *)(p + %u));\n", i, 32 * i);
    }
    emit("a0 = _mm256_xor_si256(a0, seed);\n");
    if (!g->rust) {
        emit("p += %u;\n"
             "n -= %u;\n", group, group);
    }

    emit("\n");
    /* After whole groups, consume successively smaller partial groups. */
    for (unsigned int j = 0; j <= levels; j++) {
        const char *keyword = j == 0 ? "while" : "if";
        emit(g->rust ? "%s p.len() >= %u {\n" : "%s (n >= %u) {\n", keyword, 32 * steps);
        emit_sparse_steps(g, steps);
        emit("}\n\n");
        if (j < levels) {
            steps = (steps + 1) / 2;
        }
    }

    if (shrink) {
        emit(g->rust ? "// Reduce at 128 and 64 bits per coefficient.\n" :
                       "/* Reduce at 128 and 64 bits per coefficient */\n");
        emit_sparse_halve(g, true, arc);
        emit_sparse_halve(g, false, arc);
        if (arc) {
            emit(g->rust ?
                 "// Restore parity with a multiple of x^15 + x + 1.\n"
                 "let bits = _mm_xor_si128(bits, _mm256_extracti128_si256::<0>(parity));\n"
                 "let bits = _mm_xor_si128(bits, _mm256_extracti128_si256::<1>(parity));\n"
                 "let fix = _mm_xor_si128(bits, _mm_srli_si128::<8>(bits));\n"
                 "let fix = _mm_unpacklo_epi64(fix, _mm_setzero_si128());\n"
                 "let r8 = _mm_xor_si128(r8, fix);\n"
                 "let r15 = _mm_xor_si128(r15, _mm_unpacklo_epi64(fix, fix));\n" :
                 "/* Restore parity with a multiple of x^15 + x + 1 */\n"
                 "bits = _mm_xor_si128(bits, _mm256_extracti128_si256(parity, 0));\n"
                 "bits = _mm_xor_si128(bits, _mm256_extracti128_si256(parity, 1));\n"
                 "__m128i fix = _mm_xor_si128(bits, _mm_srli_si128(bits, 8));\n"
                 "fix = _mm_unpacklo_epi64(fix, _mm_setzero_si128());\n"
                 "r8 = _mm_xor_si128(r8, fix);\n"
                 "r15 = _mm_xor_si128(r15, _mm_unpacklo_epi64(fix, fix));\n");
        }
    }

    /* Copy a fixed suffix ending at the input end. The state overwrites its overlap. */
    unsigned int tail = steps * 32;
    emit_fold_info(g, size + tail);
    if (g->rust) {
        emit("let n = p.len();\n"
             "let mut tmp = [0u8; %u];\n"
             "tmp[%u + n..%u + n].copy_from_slice(&data[data.len() - %u..]);\n",
             size + tail, size - tail, size, tail);
    } else {
        emit("uint8_t tmp[%u];\n"
             "memcpy(tmp + %u + n, p + n - %u, %u);\n", size + tail, size - tail, tail, tail);
    }
    for (unsigned int i = 0; i < (shrink ? 8 : d); i++) {
        const char *store = shrink ? "_mm_storeu_si128" : "_mm256_storeu_si256";
        emit(g->rust ? "%s(tmp.as_mut_ptr().add(%u).cast(), %s%u);\n" :
                       "%s((void *)(tmp + %u), %s%u);\n", store, (shrink ? 16 : 32) * i,
             shrink ? "r" : "a", shrink ? i + 8 : i);
    }
    if (g->rust) {
        emit(    "update_blocks(0, &tmp[..%u + n]).0\n"
             "}\n", size);
    } else {
        emit("_mm256_zeroupper();\n"
             "return ${name}_clmul(0, tmp, %u + n);\n", size);
    }
}

/*
 * The prefix representative moves past the XOR stream by groups * d + 16
 * bytes. Split the group count into two hex digits, including the extra
 * block in the low digit. Generate the powers by stepping d bytes at a
 * time modulo P so even the longest distance works with 16-bit int.
 */
static void emit_mixed_powers(const struct gen *g, unsigned int d)
{
    const struct model *m = &g->m;
    reg_t step = xpow_mod(m, 8 * d);
    reg_t x = xpow_mod(m, 8 * d - m->refin);

    emit(g->rust ? "const POWERS: [u128; 31] = [\n" : "static const uint64_t powers[31][2] = {\n");
    for (unsigned int i = 0; i <= 240; i++) {
        if (i < 16 || i % 16 == 0) {
            reg_t lo = !i ? xpow_mod(m, 128 - m->refin) :
                       i < 16 ? feed_bits(m, x, 0, 128) : x;
            reg_t hi = feed_bits(m, lo, 0, 64);
            if (m->refin) {
                reg_t tmp = reflect(hi, 64);
                hi = reflect(lo, 64);
                lo = tmp;
            }
            if (g->rust) {
                emit("0x%016" PRIx64 "%016" PRIx64 ",\n", hi, lo);
            } else {
                emit("{ %s, %s },\n", hex(lo, 16), hex(hi, 16));
            }
        }
        if (i) {
            reg_t product = 0;
            for (reg_t b = step; b; b >>= 1) {
                if (b & 1) product ^= x;
                x = feed_bits(m, x, 0, 1);
            }
            x = product;
        }
    }
    emit(g->rust ? "];\n\n" : "};\n\n");
}

/*
 * At offset i, a delay b reads ring[d+i-b]. For i < b the first copy
 * supplies the previous group, otherwise the second supplies this group.
 * The shortest delay must cover a full vector, even in the final drain.
 */
static void emit_mixed_vector(const struct gen *g, unsigned int d, unsigned int offset, bool drain)
{
    const struct fold_plan *f = &g->fold;

    if (g->rust) {
        emit("let v = mix(&bytes[i..], &ring[i..]);\n"
             "ring[i..i + 32].copy_from_slice(&v);\n");
        if (!drain) emit("ring[i + %u..i + %u].copy_from_slice(&v);\n", d, d + 32);
        return;
    }
    emit("__m256i v%u = _mm256_loadu_si256((const void *)(p + i%s));\n",
         offset, offset ? str(" + %u", offset) : "");
    for (unsigned int j = 1; j < f->count; j++) {
        unsigned int delta = d + offset - (f->taps[0] - f->taps[j]);
        emit("v%u = _mm256_xor_si256(v%u, _mm256_loadu_si256((const void *)(ring + i + %u)));\n",
             offset, offset, delta);
    }
    emit("_mm256_storeu_si256((void *)(ring + i + %u), v%u);\n", offset, offset);
    if (!drain) emit("_mm256_storeu_si256((void *)(ring + i + %u), v%u);\n", d + offset, offset);
}

static void emit_mixed_rust_helpers(const struct gen *g, unsigned int d)
{
    const struct fold_plan *f = &g->fold;

    emit_rust_block(g->m.refin);
    emit("#[inline]\n"
         "fn fold(x: u128, k: u128, data: u128) -> u128 {\n"
             "// SAFETY: cfg requires PCLMULQDQ. Both types hold any 128 bits.\n"
             "unsafe {\n"
                 "let a = core::mem::transmute::<u128, __m128i>(x);\n"
                 "let b = core::mem::transmute::<u128, __m128i>(k);\n"
                 "let v = core::mem::transmute::<u128, __m128i>(data);\n"
                 "let lo = _mm_clmulepi64_si128::<0x00>(a, b);\n"
                 "let hi = _mm_clmulepi64_si128::<0x11>(a, b);\n"
                 "// Keep the XOR in vector registers across iterations.\n"
                 "let sum = _mm_xor_si128(_mm_xor_si128(lo, hi), v);\n"
                 "core::mem::transmute::<__m128i, u128>(sum)\n"
             "}\n"
         "}\n\n"
         "#[inline]\n"
         "fn mix(bytes: &[u8], history: &[u8]) -> [u8; 32] {\n"
             "let load = |s: &[u8]| {\n"
                 "let b: [u8; 32] = s[..32].try_into().unwrap();\n"
                 "// SAFETY: both types hold any 256 bits.\n"
                 "unsafe { core::mem::transmute::<[u8; 32], __m256i>(b) }\n"
             "};\n"
             "// SAFETY: cfg requires AVX2. Both types hold any 256 bits.\n"
             "unsafe {\n"
                 "let mut v = load(bytes);\n");
    for (unsigned int j = 1; j < f->count; j++) {
        unsigned int delta = d - (f->taps[0] - f->taps[j]);
        emit(    "v = _mm256_xor_si256(v, load(&history[%u..]));\n", delta);
    }
    emit(        "core::mem::transmute::<__m256i, [u8; 32]>(v)\n"
             "}\n"
         "}\n\n");
}

static void emit_mixed_stride(const struct gen *g, const char *offset)
{
    for (unsigned int i = 0; i < g->fold.lanes; i++) {
        if (g->rust) {
            emit("a%u = fold(a%u, k, block(&pre[%s%u..%s%u]));\n",
                 i, i, offset, 16 * i, offset, 16 * (i + 1));
        } else {
            emit("a%u = ${name}_v128_fold(a%u, k, ${name}_v128_load(prefix + %u));\n", i, i, 16 * i);
        }
    }
}

/*
 * One loop advances independent streams. CLMUL covers the prefix, XOR the
 * suffix. Drain one extra group of input into the first half of the ring.
 * Zeroing the second half discards feedback beyond the end of that group.
 */
static void emit_fold_mixed(const struct gen *g)
{
    const struct fold_plan *f = &g->fold;
    unsigned int step = 32 * f->vectors;
    unsigned int d = (f->taps[0] + step - 1) / step * step;
    unsigned int lanes = f->lanes;
    unsigned int stride = 16 * lanes;
    unsigned int a = d / step * stride;
    /* Only the reflected IEEE schedule has been tuned for a combined finish. */
    bool combine = g->m.width == 32 && g->m.poly == 0x04c11db7 && g->m.refin;
    const char *k = clmul_constants(g, stride * 8);

    if (f->cutoff < stride + 2 * d + a || f->taps[0] - f->taps[1] < 32) {
        fail("internal error: invalid mixed folding schedule");
    }
    if (combine && (stride != 96 || d != 320 || a != 480)) {
        fail("internal error: invalid IEEE folding schedule");
    }
    emit_fold_info(g, 2 * d);
    if (g->rust) emit_mixed_rust_helpers(g, d);
    emit_mixed_powers(g, d);
    if (g->rust) {
        emit("let mut data = data;\n"
             "let mut c = c;\n"
             "while data.len() >= %u {\n"
                 "// Advance the prefix by CLMUL and the suffix by XOR in parallel.\n"
                 "let groups = ((data.len() - %u) / %u).min(255);\n", f->cutoff, stride + d, a + d);
        if (combine) {
            emit("// Fold whole strides into the prefix unless another full group remains.\n"
                 "let rem = data.len() - 416 - groups * 800;\n"
                 "let head = if rem < 800 { rem / 96 * 96 } else { 0 };\n"
                 "let (prefix, rest) = data.split_at(96 + groups * 480 + head);\n");
        } else {
            emit("let (prefix, rest) = data.split_at(%u + groups * %u);\n", stride, a);
        }
        emit(    "let (suffix, rest) = rest.split_at(groups * %u);\n"
                 "let (bytes, tail) = rest.split_at(%u);\n"
                 "let mut ring = [0u8; %u];\n"
                 "let k = %s;\n", d, d, 2 * d, k);
    } else {
        /* Amortise alignment over long updates with two XOR vectors per step. */
        if (f->vectors == 2 && lanes % 2 == 0 && f->cutoff < 32768) {
            emit("/* Fold 16 to 47 bytes to align both streams on a 32-byte boundary. */\n"
                 "if (n >= 32768 && ((uintptr_t)p & 31)) {\n"
                     "size_t lead = 16 + (-(uintptr_t)(p + 16) & 31);\n"
                     "c = ${name}_clmul(c, p, lead);\n"
                     "p += lead;\n"
                     "n -= lead;\n"
                 "}\n\n");
        }
        emit("while (n >= %u) {\n"
                 "/* Advance the prefix by CLMUL and the suffix by XOR in parallel. */\n"
                 "size_t groups = (n - %u) / %u;\n"
                 "if (groups > 255) groups = 255;\n"
                 "const uint8_t *prefix = p;\n"
                 "uint8_t ring[%u] __attribute__((aligned(32)));\n"
                 "/* The second copy only supplies bytes written in this group. */\n"
                 "memset(ring, 0, %u);\n"
                 "const __m128i k = %s;\n", f->cutoff, stride + d, a + d, 2 * d, d, k);
    }
    for (unsigned int i = 0; i < lanes; i++) {
        if (g->rust) {
            emit("let mut a%u = block(&prefix[%u..%u]);\n", i, 16 * i, 16 * (i + 1));
        } else {
            emit("__m128i a%u = ${name}_v128_load(prefix + %u);\n", i, 16 * i);
        }
    }
    if (g->rust) {
        emit(    "a0 ^= %s;\n\n", g->m.refin ? "c as u128" : "(c as u128) << 64");
        if (combine) {
            emit("let (first, rest_prefix) = prefix[96..].split_at(head);\n"
                 "for pre in first.chunks_exact(96) {\n");
            emit_mixed_stride(g, "");
            emit("}\n"
                 "let prefix = rest_prefix.chunks_exact(480);\n");
        } else {
            emit("let prefix = prefix[%u..].chunks_exact(%u);\n", stride, a);
        }
        emit(    "for (pre, bytes) in prefix.zip(suffix.chunks_exact(%u)) {\n"
                     "for j in 0..%u {\n"
                         "let i = j * %u;\n", d, d / step, step);
    } else {
        emit(    "a0 = _mm_xor_si128(a0, ${name}_v128_make(%s));\n"
                 "prefix += %u;\n", g->m.refin ? "0, c" : "c, 0", stride);
        if (combine) {
            emit("n -= 416 + groups * 800;\n"
                 "/* Fold whole strides into the prefix unless another full group remains. */\n"
                 "while (n >= 96 && n < 800) {\n");
            emit_mixed_stride(g, "");
            emit(    "prefix += 96;\n"
                     "n -= 96;\n"
                 "}\n"
                 "p = prefix + groups * 480;\n\n");
        } else {
            emit("p = prefix + groups * %u;\n"
                 "n -= %u + groups * %u;\n\n", a, stride + d, a + d);
        }
        emit(    "for (size_t group = 0; group < groups; group++) {\n"
                     "for (size_t i = 0; i < %u; i += %u) {\n", d, step);
    }
    for (unsigned int j = 0; j < f->vectors; j++) {
        if (g->rust && j) emit("let i = i + 32;\n");
        emit_mixed_vector(g, d, j * 32, false);
    }
    if (g->rust) emit("let pos = j * %u;\n", stride);
    emit_mixed_stride(g, "pos + ");
    if (g->rust) {
        emit(        "}\n"
                 "}\n\n"
                 "// Move the prefix past the XOR stream in two base-16 steps.\n"
                 "let mut z = a%u;\n", lanes - 1);
    } else {
        emit(            "prefix += %u;\n"
                     "}\n"
                     "p += %u;\n"
                 "}\n\n"
                 "/* Move the prefix past the XOR stream in two base-16 steps. */\n"
                 "__m128i z = a%u;\n", stride, d, lanes - 1);
    }
    for (unsigned int i = 0; i + 1 < lanes; i++) {
        const char *merge = clmul_constants(g, (lanes - 1 - i) * 128);
        emit(g->rust ? "z = fold(a%u, %s, z);\n" :
                       "z = _mm_xor_si128(z, ${name}_v128_advance(a%u, %s));\n", i, merge);
    }
    if (g->rust) {
        emit(    "z = fold(z, POWERS[groups & 15], 0);\n"
                 "if groups >= 16 {\n"
                     "z = fold(z, POWERS[15 + (groups >> 4)], 0);\n"
                 "}\n\n"
                 "// Drain only the feedback from preceding groups.\n"
                 "ring[%u..].fill(0);\n"
                 "for i in (0..%u).step_by(32) {\n"
                     "let v = mix(&bytes[i..], &ring[i..]);\n"
                     "ring[i..i + 32].copy_from_slice(&v);\n"
                 "}\n"
                 "let first = block(&ring[..16]) ^ z;\n"
                 "ring[..16].copy_from_slice(&first.to_%s_bytes());\n", d, d, g->m.refin ? "le" : "be");
        if (combine) {
            emit("let extra = if tail.len() < 96 { tail.len() } else { 0 };\n"
                 "if extra != 0 {\n"
                     "// Append the tail with a fixed-size copy, then restore the overlap.\n"
                     "let saved: [u8; 96] = ring[224..320].try_into().unwrap();\n"
                     "ring[224 + extra..320 + extra].copy_from_slice(&rest[224 + extra..320 + extra]);\n"
                     "ring[224..320].copy_from_slice(&saved);\n"
                 "}\n");
        } else {
            emit("let extra = if tail.len() < 16 { tail.len() } else { 0 };\n"
                 "ring[%u..%u + extra].copy_from_slice(&tail[..extra]);\n", d, d);
        }
        emit(    "c = update_blocks(0, &ring[..%u + extra]).0;\n"
                 "data = &tail[extra..];\n"
             "}\n"
             "if data.is_empty() {\n"
                 "c\n"
             "} else {\n"
                 "update_blocks(c, data).0\n"
             "}\n", d);
    } else {
        emit(    "z = ${name}_v128_advance(z, _mm_loadu_si128((const void *)powers[groups & 15]));\n"
                 "if (groups >= 16) {\n"
                     "z = ${name}_v128_advance(z, _mm_loadu_si128((const void *)powers[15 + (groups >> 4)]));\n"
                 "}\n\n"
                 "/* Drain only the feedback from preceding groups. */\n"
                 "memset(ring + %u, 0, %u);\n"
                 "for (size_t i = 0; i < %u; i += 32) {\n", d, d, d);
        emit_mixed_vector(g, d, 0, true);
        emit(    "}\n"
                 "p += %u;\n"
                 "z = _mm_xor_si128(z, ${name}_v128_load(ring));\n"
                 "_mm_storeu_si128((void *)ring, %s);\n", d, g->m.refin ? "z" : str("${name}_v128_reverse(z)"));
        if (combine) {
            emit("if (n < 96) {\n"
                     "/* Append the tail with a fixed-size copy, then restore the overlap. */\n"
                     "uint8_t saved[96];\n"
                     "memcpy(saved, ring + 224, 96);\n"
                     "memcpy(ring + 224 + n, p + n - 96, 96);\n"
                     "memcpy(ring + 224, saved, 96);\n"
                     "_mm256_zeroupper();\n"
                     "return ${name}_clmul(0, ring, 320 + n);\n"
                 "}\n"
                 "_mm256_zeroupper();\n");
        } else {
            emit("_mm256_zeroupper();\n"
                 "if (n < 16) {\n"
                     "memcpy(ring + %u, p, n);\n"
                     "return ${name}_clmul(0, ring, %u + n);\n"
                 "}\n", d, d);
        }
        emit(    "c = ${name}_clmul(0, ring, %u);\n"
             "}\n"
             "return ${name}_clmul(c, p, n);\n",
             d);
    }
}

/*
 * A shift by one period leaves the CRC contribution of each byte unchanged.
 * XOR complete periods together and reduce once with the original seed. For
 * a partial last vector, overlapping stores write identical bytes. Copying
 * a full period from the end before those stores keeps the suffix in place.
 */
static void emit_fold_period(const struct gen *g)
{
    unsigned int d = g->fold.period;
    unsigned int vectors = (d + 31) / 32;

    emit_fold_info(g, 2 * d);
    if (g->rust) {
        emit("let tail = data.len() %% %u;\n"
             "let mut buf = [0u8; %u];\n"
             "buf[tail..tail + %u].copy_from_slice(&data[data.len() - %u..]);\n"
             "// SAFETY: AVX2 is enabled. Every 32-byte access fits in one stripe.\n"
             "unsafe {\n", d, 2 * d, d, d);
    } else {
        emit("size_t tail = n %% %u;\n"
             "uint8_t buf[%u];\n\n"
             "memcpy(buf + tail, p + n - %u, %u);\n", d, 2 * d, d, d);
    }
    for (unsigned int i = 0; i < vectors; i++) {
        emit(g->rust ? "let mut a%u = _mm256_setzero_si256();\n" :
                       "__m256i a%u = _mm256_setzero_si256();\n", i);
    }
    emit(g->rust ? "for stripe in data.chunks_exact(%u) {\n" :
                   "for (size_t i = 0; i < n - tail; i += %u) {\n", d);
    for (unsigned int i = 0; i < vectors; i++) {
        unsigned int off = i + 1 == vectors ? d - 32 : 32 * i;
        emit(g->rust ? "a%u = _mm256_xor_si256(a%u, _mm256_loadu_si256(stripe.as_ptr().add(%u).cast()));\n" :
                       "a%u = _mm256_xor_si256(a%u, _mm256_loadu_si256((const void *)(p + i + %u)));\n",
             i, i, off);
    }
    emit("}\n");
    for (unsigned int i = 0; i < vectors; i++) {
        unsigned int off = i + 1 == vectors ? d - 32 : 32 * i;
        emit(g->rust ? "_mm256_storeu_si256(buf.as_mut_ptr().add(%u).cast(), a%u);\n" :
                       "_mm256_storeu_si256((void *)(buf + %u), a%u);\n", off, i);
    }
    if (g->rust) {
        emit("}\n"
             "update_blocks(c, &buf[..%u + tail]).0\n", d);
    } else {
        emit("_mm256_zeroupper();\n"
             "return ${name}_clmul(c, buf, %u + tail);\n", d);
    }
}

#define RUST_XOR "#[cfg(all(\n" \
                 "\ttarget_arch = \"x86_64\",\n" \
                 "\ttarget_feature = \"sse2\",\n" \
                 "\ttarget_feature = \"pclmulqdq\",\n" \
                 "\ttarget_feature = \"ssse3\",\n" \
                 "\ttarget_feature = \"avx2\"\n" \
                 "))]\n"

static void emit_xor_fold(const struct gen *g)
{
    if (g->fold.kind == FOLD_NONE) return;
    if (g->rust) {
        emit(RUST_XOR
             "fn xor_fold(c: u64, data: &[u8]) -> u64 {\n"
                 "use core::arch::x86_64::*;\n\n");
    } else {
        emit("#if defined(__x86_64__) && defined(${NAME}_CLMUL)\n"
             "#include <string.h>\n\n");
        if (shrink_sparse(g)) {
            /*
             * GCC 15 merges integer XORs across the 16-vector loop and
             * spills live vectors. VXORPS is bitwise and keeps the original
             * dependency chains. The casts generate no instructions.
             */
            emit("__attribute__((target(\"avx2\")))\n"
                 "static inline __m256i ${name}_v256_xor(__m256i a, __m256i b)\n"
                 "{\n"
                     "__m256 x = _mm256_castsi256_ps(a);\n"
                     "__m256 y = _mm256_castsi256_ps(b);\n"
                     "return _mm256_castps_si256(_mm256_xor_ps(x, y));\n"
                 "}\n\n");
        }
        emit("__attribute__((target(\"avx2,pclmul,ssse3\"), noinline))\n"
             "static uint64_t ${name}_xor_fold(uint64_t c, const uint8_t *p, size_t n)\n"
             "{\n");
    }
    switch (g->fold.kind) {
    case FOLD_PERIOD: emit_fold_period(g); break;
    case FOLD_SPARSE: emit_fold_sparse(g); break;
    case FOLD_MIXED: emit_fold_mixed(g); break;
    case FOLD_NONE: break;
    }
    emit(g->rust ? "}\n\n" : "}\n#endif\n\n");
}

static void emit_rust_update(const struct gen *g)
{
    bool wide = g->algo == ALGO_INTERLEAVED || uses_clmul(g);
    bool right = g->m.refin;
    const char *endian = right ? "le" : "be";
    unsigned int t = g->tbits;

    bool clmul = uses_clmul(g);

    if (clmul) {
        emit_rust_clmul(g);
        emit_xor_fold(g);
        emit(RUST_NO_CLMUL
             "fn update_blocks(mut c: u64, data: &[u8]) -> (u64, &[u8]) {\n");
    }
    if (wide) {
        emit("#[inline]\n"
             "fn load(bytes: &[u8]) -> u64 {\n"
                 "u64::from_%s_bytes(bytes.try_into().unwrap())\n"
             "}\n\n", endian);
        emit_rust_word(g, 8, 0);
        if (g->interleave > 1) emit_rust_word(g, 8, 8);
        if (clmul) {
            emit_rust_interleaved(g);
            emit(    "(c, words.remainder())\n"
                 "}\n\n");
        }
    } else if (g->algo == ALGO_WORD) {
        emit_rust_word(g, 4, 0);
    }
    emit("/// Add a slice to the running state.\n"
         "pub fn update(mut crc: ${type}, data: &[u8]) -> ${type} {\n");
    if (wide) {
        if (clmul) {
            emit("const MIN_BLOCK: usize = if cfg!(" RUST_FEATURES ") {\n"
                     "4\n"
                 "} else {\n"
                     "8\n"
                 "};\n"
                 "let data = if data.len() >= MIN_BLOCK {\n");
        }
        emit(        "let %sc = %s;\n", clmul ? "" : "mut ", t == 64 ? "crc" :
                     right ? "crc as u64" : str("(crc as u64) << %u", 64 - t));
        if (clmul) {
            if (g->fold.kind != FOLD_NONE) {
                emit(    RUST_XOR
                         "if data.len() >= %u {\n"
                             "let folded = xor_fold(c, data);\n"
                             "return %s;\n"
                         "}\n", g->fold.cutoff, t == 64 ? "folded" :
                     right ? str("folded as ${type}") : str("(folded >> %u) as ${type}", 64 - t));
            }
            emit(    "let (c, rest) = update_blocks(c, data);\n");
        } else {
            emit_rust_interleaved(g);
        }
        emit(        "crc = %s;\n", t == 64 ? "c" :
                     right ? str("c as ${type}") : str("(c >> %u) as ${type}", 64 - t));
        if (clmul) {
            emit(    "rest\n"
                 "} else {\n"
                     "data\n"
                 "};\n");
        }
    } else if (g->algo == ALGO_WORD) {
        emit("let mut words = data.chunks_exact(4);\n"
             "for bytes in &mut words {\n"
                 "let x = u32::from_%s_bytes(bytes.try_into().unwrap());\n", endian);
        if (t == 64) {
            emit("crc = (crc %s 32) ^ word(x ^ %s);\n", right ? ">>" : "<<",
                 right ? "crc as u32" : "(crc >> 32) as u32");
        } else {
            emit("crc = word(x ^ %s);\n", t == 32 ? "crc" :
                 right ? "crc as u32" : str("((crc as u32) << %u)", 32 - t));
        }
        emit("}\n");
    }
    emit(    "for &byte in %s {\n"
                 "crc = next(crc, byte);\n"
             "}\n"
             "crc\n"
         "}\n\n", (wide && !clmul) || g->algo == ALGO_WORD ? "words.remainder()" : "data");
}

static void emit_rust(const struct gen *g)
{
    const struct model *m = &g->m;
    const char *result = m->refin != m->refout ? "crc.reverse_bits()" : "crc";

    emit_header_comment(g);
    if (table_size(g)) {
        unsigned int parts = table_layout(g).parts;
        emit_table_parts(g, 0, uses_clmul(g) ? 1 : parts > 8 ? 8 : parts);
        emit("\n");
    }
    emit("/// Start a new calculation.\n"
         "#[inline]\n"
         "pub const fn init() -> ${type} {\n"
             "%s\n"
         "}\n\n", rconst(g, init_register(g)));
    emit_rust_next(g);
    emit_rust_update(g);
    if (g->shift && !m->refout) {
        result = str(m->xorout ? "(%s >> %u)" : "%s >> %u", result, g->shift);
    }
    if (m->xorout) {
        result = str("%s ^ %s", result, rconst(g, m->xorout));
    }
    emit("/// Convert the running state to a CRC.\n"
         "#[inline]\n"
         "pub const fn finalize(crc: ${type}) -> ${type} {\n"
             "%s\n"
         "}\n\n"
         "/// Calculate the CRC of a complete slice.\n"
         "#[inline]\n"
         "pub fn calc(data: &[u8]) -> ${type} {\n"
             "finalize(update(init(), data))\n"
         "}\n", result);
    if (g->test) {
        emit("\n#[cfg(test)]\n"
             "mod tests {\n"
                 "use super::*;\n\n");
        emit_test_vectors(g);
        emit_fold_test(g);
        emit(    "#[test]\n"
                 "fn reference_vectors() {\n"
                     "assert_eq!(calc(b\"123456789\"), %s);\n"
                     "for (offset, row) in EXPECTED.iter().enumerate() {\n"
                         "for (len, &want) in row.iter().enumerate() {\n"
                             "let data = &DATA[offset..offset + len];\n"
                             "assert_eq!(calc(data), want, \"offset {offset}, len {len}\");\n"
                             "assert_eq!(finalize(data.iter().copied().fold(init(), next)), want);\n"
                             "for cut in 0..=len {\n"
                                 "let (a, b) = data.split_at(cut);\n"
                                 "let state = update(init(), a);\n"
                                 "assert_eq!(finalize(update(state, b)), want, \"cut {cut}, len {len}\");\n"
                             "}\n"
                         "}\n"
                     "}\n"
                 "}\n"
             "}\n", hex(crc_check(m), (m->width + 3) / 4));
    }
}


/*
 * Command line
 */

static const char *progname = "universal_crc";

static void fail(const char *fmt, ...)
{
    va_list ap;

    fprintf(stderr, "%s: ", progname);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    exit(1);
}

static void usage_error(const char *fmt, ...)
{
    va_list ap;

    fprintf(stderr, "%s: ", progname);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\nTry '%s --help' for more information.\n", progname);
    exit(2);
}

static void help(void)
{
    size_t i;

    printf("universal_crc version " VERSION "\n"
           "Copyright (C) 2011-2026 " CONTACT "\n\n");
    printf("Usage: %s [OPTION]... [KEY=VALUE]...\n"
           "Generate C99 or Rust code that calculates a CRC.\n\n", progname);
    printf("CRC parameters, named as in the CRC catalogue\n"
           "(https://reveng.sourceforge.io/crc-catalogue/):\n"
           "  -m, --model=NAME      start from a catalogue model, such as CRC-32 or\n"
           "                        CRC-16/MODBUS; see --list-models\n"
           "  -w, --width=BITS      register width in bits, 1-64\n"
           "  -p, --poly=HEX        polynomial in normal form, without the x^width term\n"
           "  -i, --init=HEX        initial register value (default 0)\n"
           "      --refin[=BOOL]    take each input byte least significant bit first\n"
           "                        (default false)\n"
           "      --refout[=BOOL]   reflect the register before the final XOR\n"
           "                        (default false)\n"
           "  -x, --xorout=HEX      XORed into the result (default 0)\n"
           "      --augmented-init=HEX\n"
           "                        instead of --init: the initial register of the\n"
           "                        augmented algorithm, as some specifications give\n"
           "                        it; it is converted to init\n\n"
           "  --width and --poly are required without --model; other options override\n"
           "  the model's parameters. Hexadecimal values may have a 0x prefix.\n\n"
           "  KEY=VALUE arguments with the keys width, poly, init, refin, refout,\n"
           "  xorout, check, residue and name are also accepted, so a model from the\n"
           "  catalogue can be pasted as it is. check and residue are verified, name\n"
           "  is ignored.\n\n");
    printf("Generated code:\n"
           "      --language=LANG   c (default, also c99) or rust (one no_std module)\n"
           "  -a, --algorithm=ALGO  algorithm, see below (default byte)\n"
           "      --interleave=N    CRCs calculated at once by the interleaved\n"
           "                        algorithm or fallback, 1-8 (default 4)\n"
           "      --name=NAME       C symbol prefix and output file stem (default crc)\n"
           "      --crc-type=TYPE   C only: unsigned CRC type at least as wide\n"
           "                        as the default, the smallest uintN_t that fits\n"
           "      --table-type=TYPE C only: table entry type, with the same rules\n"
           "                        (default: the CRC type)\n"
           "  -o, --output=DIR      write NAME.h and NAME.c or NAME.rs in DIR\n"
           "                        (default: one file on standard output)\n"
           "      --test            add NAME_test.c or inline Rust unit tests\n\n");
    printf("Other:\n"
           "      --list-models     list the catalogue models\n"
           "      --self-check      check the built-in models\n"
           "  -h, --help            show this help\n"
           "  -V, --version         show the version\n\n");
    printf("Algorithms:\n");
    for (i = 0; i < ALGORITHM_COUNT; i++) {
        printf("  %-12s %s\n", algorithms[i].name, algorithms[i].description);
    }
    printf("\n"
           "  Rust selects clmul at compile time (x86-64 pclmulqdq or ARM64 aes).\n"
           "  For longer inputs, try xor-fold on x86-64 with AVX2, SSSE3 and PCLMULQDQ.\n"
           "  For updates of 4 bytes or more, try clmul with hardware acceleration.\n"
           "  On other out-of-order 64-bit CPUs, try interleaved.\n"
           "  On 32-bit and in-order CPUs, try word or byte. Use bitwise, nibble or\n"
           "  nibble2 where memory is tight.\n\n");
    printf("Examples:\n"
           "  %s --model=CRC-32 --algorithm=word\n"
           "  %s --width=16 --poly=0x1021 --init=0xffff --name=crc16\n"
           "  %s width=16 poly=0x8005 init=0xffff refin=true refout=true \\\n"
           "      xorout=0x0000 check=0x4b37\n\n",
           progname, progname, progname);
    printf("Report bugs to " CONTACT ".\n");
}

static void version(void)
{
    printf("universal_crc " VERSION "\n"
           "Copyright (C) 2011-2026 " CONTACT "\n"
           "This program is free software; you can redistribute it and/or modify\n"
           "it under the terms of the GNU General Public License as published by\n"
           "the Free Software Foundation, version 3 of the License.\n"
           "There is NO WARRANTY, to the extent permitted by law.\n\n"
           "The generated code is free to use, copy, modify and distribute for any\n"
           "purpose, without conditions.\n");
}

static void list_models(void)
{
    size_t i;

    for (i = 0; i < CATALOGUE_SIZE; i++) {
        const struct catalogue_entry *e = &catalogue[i];
        int digits = (int)(e->width + 3) / 4;

        printf("width=%u  poly=0x%0*" PRIx64 "  init=0x%0*" PRIx64 "  refin=%s  refout=%s"
               "  xorout=0x%0*" PRIx64 "  check=0x%0*" PRIx64 "  residue=0x%0*" PRIx64
               "  name=\"%s\"",
               e->width, digits, e->poly, digits, e->init,
               e->refin ? "true" : "false", e->refout ? "true" : "false",
               digits, e->xorout, digits, e->check, digits, e->residue, e->name);
        if (*e->aliases) {
            printf("  aliases=\"%s\"", e->aliases);
        }
        printf("\n");
    }
}

static int self_check(void)
{
    size_t i;
    int errors = 0;

    for (i = 0; i < CATALOGUE_SIZE; i++) {
        const struct catalogue_entry *e = &catalogue[i];
        struct model m = entry_model(e);

        if (crc_check(&m) != e->check) {
            printf("%s: check value differs\n", e->name);
            errors++;
        }
        if (crc_residue(&m) != e->residue) {
            printf("%s: residue differs\n", e->name);
            errors++;
        }
        if (find_model(e->name) != e) {
            printf("%s: name is not unique\n", e->name);
            errors++;
        }
    }
    printf("%u models: %s\n", (unsigned int)CATALOGUE_SIZE, errors ? "FAIL" : "OK");
    return errors ? 1 : 0;
}

enum opt_id {
    OPT_MODEL, OPT_WIDTH, OPT_POLY, OPT_INIT, OPT_REFIN, OPT_REFOUT, OPT_XOROUT,
    OPT_AUGMENTED_INIT, OPT_CHECK, OPT_RESIDUE, OPT_MODEL_NAME,
    OPT_LANGUAGE, OPT_ALGORITHM, OPT_INTERLEAVE, OPT_NAME, OPT_CRC_TYPE, OPT_TABLE_TYPE, OPT_OUTPUT, OPT_TEST,
    OPT_LIST_MODELS, OPT_SELF_CHECK, OPT_HELP, OPT_VERSION
};

enum opt_arg { ARG_NONE, ARG_REQUIRED, ARG_OPTIONAL };

static const struct option_def {
    const char *name;
    char short_name;
    enum opt_arg arg;
    enum opt_id id;
} option_defs[] = {
    { "model", 'm', ARG_REQUIRED, OPT_MODEL },
    { "width", 'w', ARG_REQUIRED, OPT_WIDTH },
    { "poly", 'p', ARG_REQUIRED, OPT_POLY },
    { "init", 'i', ARG_REQUIRED, OPT_INIT },
    { "refin", 0, ARG_OPTIONAL, OPT_REFIN },
    { "refout", 0, ARG_OPTIONAL, OPT_REFOUT },
    { "xorout", 'x', ARG_REQUIRED, OPT_XOROUT },
    { "augmented-init", 0, ARG_REQUIRED, OPT_AUGMENTED_INIT },
    { "language", 0, ARG_REQUIRED, OPT_LANGUAGE },
    { "algorithm", 'a', ARG_REQUIRED, OPT_ALGORITHM },
    { "interleave", 0, ARG_REQUIRED, OPT_INTERLEAVE },
    { "name", 0, ARG_REQUIRED, OPT_NAME },
    { "crc-type", 0, ARG_REQUIRED, OPT_CRC_TYPE },
    { "table-type", 0, ARG_REQUIRED, OPT_TABLE_TYPE },
    { "output", 'o', ARG_REQUIRED, OPT_OUTPUT },
    { "test", 0, ARG_NONE, OPT_TEST },
    { "list-models", 0, ARG_NONE, OPT_LIST_MODELS },
    { "self-check", 0, ARG_NONE, OPT_SELF_CHECK },
    { "help", 'h', ARG_NONE, OPT_HELP },
    { "version", 'V', ARG_NONE, OPT_VERSION },
};

#define OPTION_COUNT (sizeof(option_defs) / sizeof(option_defs[0]))

/* Catalogue-style KEY=VALUE arguments */
static const struct {
    const char *key;
    enum opt_id id;
} key_defs[] = {
    { "width", OPT_WIDTH }, { "poly", OPT_POLY }, { "init", OPT_INIT },
    { "refin", OPT_REFIN }, { "refout", OPT_REFOUT }, { "xorout", OPT_XOROUT },
    { "check", OPT_CHECK }, { "residue", OPT_RESIDUE }, { "name", OPT_MODEL_NAME },
};

#define KEY_COUNT (sizeof(key_defs) / sizeof(key_defs[0]))

struct options {
    const char *model;
    bool have_width, have_poly, have_init, have_refin, have_refout, have_xorout;
    bool have_check, have_residue;
    unsigned int width;
    reg_t poly, init, xorout, check, residue;
    bool refin, refout;
    bool have_augmented_init;
    reg_t augmented_init;
    enum algo algo;
    unsigned int interleave;
    const char *name, *crc_type, *table_type, *output;
    bool rust, test, list_models, self_check;
};

static reg_t parse_hex(const char *option, const char *value)
{
    const char *p = value;
    reg_t result = 0;
    int digits = 0;

    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
    }
    for (; *p; p++) {
        int d;
        if (*p >= '0' && *p <= '9') {
            d = *p - '0';
        } else if (*p >= 'a' && *p <= 'f') {
            d = *p - 'a' + 10;
        } else if (*p >= 'A' && *p <= 'F') {
            d = *p - 'A' + 10;
        } else {
            usage_error("invalid hexadecimal value for %s: '%s'", option, value);
            return 0;
        }
        if (result >> 60) {
            usage_error("value for %s is larger than 64 bits: '%s'", option, value);
        }
        result = result << 4 | (reg_t)d;
        digits++;
    }
    if (digits == 0) {
        usage_error("missing hexadecimal value for %s", option);
    }
    return result;
}

static unsigned int parse_number(const char *option, const char *value, unsigned int min,
                                 unsigned int max)
{
    char *end;
    unsigned long n;

    errno = 0;
    n = strtoul(value, &end, 10);
    if (!isdigit((unsigned char)value[0]) || *end || errno || n < min || n > max) {
        usage_error("%s must be a number from %u to %u: '%s'", option, min, max, value);
    }
    return (unsigned int)n;
}

static bool parse_bool(const char *option, const char *value)
{
    if (!strcmp(value, "true") || !strcmp(value, "1") || !strcmp(value, "yes")) {
        return true;
    }
    if (!strcmp(value, "false") || !strcmp(value, "0") || !strcmp(value, "no")) {
        return false;
    }
    usage_error("%s must be true or false: '%s'", option, value);
    return false;
}

/* A C identifier that starts with a letter, so its upper case is not reserved */
static bool valid_identifier(const char *s)
{
    if (!isalpha((unsigned char)*s)) {
        return false;
    }
    for (; *s; s++) {
        if (!isalnum((unsigned char)*s) && *s != '_') {
            return false;
        }
    }
    return true;
}

/*
 * The bits a standard unsigned integer type has at least, 0 for a standard
 * signed type, or -1 for a type that is not known, such as a typedef
 */
static int type_bits(const char *type)
{
    static const struct {
        const char *name;
        int bits;
    } types[] = {
        { "unsigned char", 8 }, { "unsigned short", 16 }, { "unsigned short int", 16 },
        { "unsigned", 16 }, { "unsigned int", 16 }, { "unsigned long", 32 },
        { "unsigned long int", 32 }, { "unsigned long long", 64 },
        { "unsigned long long int", 64 }, { "uintmax_t", 64 },
        { "char", 0 }, { "signed char", 0 }, { "short", 0 }, { "short int", 0 },
        { "signed short", 0 }, { "signed short int", 0 }, { "int", 0 }, { "signed", 0 },
        { "signed int", 0 }, { "long", 0 }, { "long int", 0 }, { "signed long", 0 },
        { "signed long int", 0 }, { "long long", 0 }, { "long long int", 0 },
        { "signed long long", 0 }, { "signed long long int", 0 }, { "intmax_t", 0 },
    };
    /* <stdint.h> types: [u]intN_t, [u]int_leastN_t and [u]int_fastN_t */
    static const char *prefixes[] = {
        "uint_least", "uint_fast", "uint", "int_least", "int_fast", "int"
    };
    size_t i;

    for (i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        if (!strcmp(type, types[i].name)) {
            return types[i].bits;
        }
    }
    for (i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        size_t len = strlen(prefixes[i]);

        if (!strncmp(type, prefixes[i], len)) {
            const char *n = type + len;
            int bits = !strcmp(n, "8_t") ? 8 : !strcmp(n, "16_t") ? 16 :
                       !strcmp(n, "32_t") ? 32 : !strcmp(n, "64_t") ? 64 : -1;

            if (bits > 0) {
                return type[0] == 'u' ? bits : 0;
            }
        }
    }
    return -1;
}

/* Refuses a --crc-type or --table-type that cannot hold the register */
static void check_type(const char *option, const char *type, unsigned int bits)
{
    int b = type ? type_bits(type) : -1;

    if (b == 0) {
        usage_error("%s must be an unsigned type: '%s'", option, type);
    }
    if (b > 0 && (unsigned int)b < bits) {
        usage_error("%s=%s is too narrow: this CRC needs a type of at least %u bits",
                    option, type, bits);
    }
}

/* A C type name: identifiers separated by single spaces, such as "unsigned long" */
static bool valid_type(const char *s)
{
    bool start = true;

    for (; *s; s++) {
        if (*s == ' ' && !start && s[1] && s[1] != ' ') {
            start = true;
        } else if (isalpha((unsigned char)*s) || *s == '_' ||
                   (!start && isdigit((unsigned char)*s))) {
            start = false;
        } else {
            return false;
        }
    }
    return !start;
}

static void set_option(struct options *o, enum opt_id id, const char *option, const char *value)
{
    size_t i;

    switch (id) {
    case OPT_MODEL:
        o->model = value;
        break;
    case OPT_WIDTH:
        o->width = parse_number(option, value, 1, 64);
        o->have_width = true;
        break;
    case OPT_POLY:
        o->poly = parse_hex(option, value);
        o->have_poly = true;
        break;
    case OPT_INIT:
        o->init = parse_hex(option, value);
        o->have_init = true;
        break;
    case OPT_REFIN:
        o->refin = value ? parse_bool(option, value) : true;
        o->have_refin = true;
        break;
    case OPT_REFOUT:
        o->refout = value ? parse_bool(option, value) : true;
        o->have_refout = true;
        break;
    case OPT_XOROUT:
        o->xorout = parse_hex(option, value);
        o->have_xorout = true;
        break;
    case OPT_CHECK:
        o->check = parse_hex(option, value);
        o->have_check = true;
        break;
    case OPT_RESIDUE:
        o->residue = parse_hex(option, value);
        o->have_residue = true;
        break;
    case OPT_MODEL_NAME:
        break;
    case OPT_AUGMENTED_INIT:
        o->augmented_init = parse_hex(option, value);
        o->have_augmented_init = true;
        break;
    case OPT_LANGUAGE:
        if (strcmp(value, "rust") && strcmp(value, "c") && strcmp(value, "c99")) {
            usage_error("--language must be c, c99 or rust");
        }
        o->rust = !strcmp(value, "rust");
        break;
    case OPT_ALGORITHM:
        for (i = 0; i < ALGORITHM_COUNT; i++) {
            if (!strcmp(value, algorithms[i].name)) {
                o->algo = algorithms[i].algo;
                return;
            }
        }
        usage_error("unknown algorithm '%s'", value);
        break;
    case OPT_INTERLEAVE:
        o->interleave = parse_number(option, value, 1, 8);
        break;
    case OPT_NAME:
        if (!valid_identifier(value) || strlen(value) > 40) {
            usage_error("--name must start with a letter and contain at most 40 characters "
                        "(letters, digits or underscores): '%s'", value);
        }
        o->name = value;
        break;
    case OPT_CRC_TYPE:
    case OPT_TABLE_TYPE:
        if (!valid_type(value) || strlen(value) > 40) {
            usage_error("invalid C type for %s: '%s'", option, value);
        }
        if (id == OPT_CRC_TYPE) {
            o->crc_type = value;
        } else {
            o->table_type = value;
        }
        break;
    case OPT_OUTPUT:
        o->output = value;
        break;
    case OPT_TEST:
        o->test = true;
        break;
    case OPT_LIST_MODELS:
        o->list_models = true;
        break;
    case OPT_SELF_CHECK:
        o->self_check = true;
        break;
    case OPT_HELP:
        help();
        exit(0);
    case OPT_VERSION:
        version();
        exit(0);
    }
}

static void parse_args(struct options *o, int argc, char *argv[])
{
    /* An option such as --refin given without its optional value */
    const char *bare_option = NULL;
    int i;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        const struct option_def *def = NULL;
        const char *value = NULL;
        char option[48];
        size_t k;

        if (arg[0] == '-' && arg[1] == '-') {
            const char *eq = strchr(arg + 2, '=');
            size_t len = eq ? (size_t)(eq - arg - 2) : strlen(arg + 2);

            for (k = 0; k < OPTION_COUNT; k++) {
                if (strlen(option_defs[k].name) == len &&
                    !strncmp(option_defs[k].name, arg + 2, len)) {
                    def = &option_defs[k];
                }
            }
            if (!def) {
                usage_error("unknown option '%s'", arg);
                return;
            }
            snprintf(option, sizeof(option), "--%s", def->name);
            if (eq) {
                if (def->arg == ARG_NONE) {
                    usage_error("%s does not take a value", option);
                }
                value = eq + 1;
            } else if (def->arg == ARG_REQUIRED) {
                if (i + 1 >= argc) {
                    usage_error("%s needs a value", option);
                }
                value = argv[++i];
            }
        } else if (arg[0] == '-' && arg[1]) {
            for (k = 0; k < OPTION_COUNT; k++) {
                if (option_defs[k].short_name == arg[1]) {
                    def = &option_defs[k];
                }
            }
            if (!def) {
                usage_error("unknown option '%s'", arg);
                return;
            }
            snprintf(option, sizeof(option), "-%c", def->short_name);
            if (def->arg == ARG_REQUIRED) {
                if (arg[2]) {
                    value = arg + 2;
                } else if (i + 1 < argc) {
                    value = argv[++i];
                } else {
                    usage_error("%s needs a value", option);
                }
            } else if (arg[2]) {
                usage_error("unknown option '%s'", arg);
            }
        } else {
            const char *eq = strchr(arg, '=');
            size_t len = eq ? (size_t)(eq - arg) : 0;

            for (k = 0; eq && k < KEY_COUNT; k++) {
                if (strlen(key_defs[k].key) == len && !strncmp(key_defs[k].key, arg, len)) {
                    snprintf(option, sizeof(option), "%s=", key_defs[k].key);
                    set_option(o, key_defs[k].id, option, eq + 1);
                    break;
                }
            }
            if (!eq && bare_option) {
                usage_error("unexpected argument '%s'; to give --%s a value, write --%s=%s",
                            arg, bare_option, bare_option, arg);
            }
            if (!eq || k == KEY_COUNT) {
                usage_error("unexpected argument '%s'", arg);
            }
            bare_option = NULL;
            continue;
        }
        set_option(o, def->id, option, value);
        bare_option = def->arg == ARG_OPTIONAL && !value ? def->name : NULL;
    }
}

/* Build the model from the options and check it */
static struct model make_model(const struct options *o)
{
    struct model m = { 0, 0, 0, false, false, 0 };
    reg_t mask;

    if (o->model) {
        const struct catalogue_entry *e = find_model(o->model);
        if (!e) {
            usage_error("unknown model '%s'; see --list-models", o->model);
            return m;
        }
        m = entry_model(e);
    }
    if (o->have_width) m.width = o->width;
    if (o->have_poly) m.poly = o->poly;
    if (o->have_init && o->have_augmented_init) {
        usage_error("give either --init or --augmented-init, not both");
    }
    if (o->have_init) m.init = o->init;
    if (o->have_augmented_init) m.init = o->augmented_init;
    if (o->have_refin) m.refin = o->refin;
    if (o->have_refout) m.refout = o->refout;
    if (o->have_xorout) m.xorout = o->xorout;

    if (!m.width || (!o->model && !o->have_poly)) {
        usage_error("--width and --poly are required, unless --model is given");
    }
    mask = width_mask(m.width);
    if (m.poly & ~mask) {
        usage_error("poly 0x%" PRIx64 " has more than %u bits", m.poly, m.width);
    }
    if (m.init & ~mask) {
        usage_error("init 0x%" PRIx64 " has more than %u bits", m.init, m.width);
    }
    if (m.xorout & ~mask) {
        usage_error("xorout 0x%" PRIx64 " has more than %u bits", m.xorout, m.width);
    }

    if (o->have_augmented_init) {
        /*
         * The augmented algorithm shifts the message through the register and
         * appends width zero bits. Its initial register, shifted by width zero
         * bits, is the initial register of the direct algorithm.
         */
        m.init = feed_bits(&m, m.init, 0, m.width);
    }

    if (o->have_check && crc_check(&m) != o->check) {
        fail("check=0x%" PRIx64 " was given, but these parameters give 0x%" PRIx64,
             o->check, crc_check(&m));
    }
    if (o->have_residue && crc_residue(&m) != o->residue) {
        fail("residue=0x%" PRIx64 " was given, but these parameters give 0x%" PRIx64,
             o->residue, crc_residue(&m));
    }
    return m;
}

/* Canonical command line for the header comment, wrapped to fit it */
static const char *make_command(const struct gen *g, const struct options *o)
{
    const struct model *m = &g->m;
    unsigned int digits = (m->width + 3) / 4;
    const char *words[14];
    const char *command = "universal_crc";
    size_t count = 0, i, line = strlen(command);

    if (g->rust) words[count++] = "--language=rust";
    words[count++] = str("--width=%u", m->width);
    words[count++] = str("--poly=%s", hex(m->poly, digits));
    words[count++] = str("--init=%s", hex(m->init, digits));
    words[count++] = str("--refin=%s", m->refin ? "true" : "false");
    words[count++] = str("--refout=%s", m->refout ? "true" : "false");
    words[count++] = str("--xorout=%s", hex(m->xorout, digits));
    for (i = 0; i < ALGORITHM_COUNT; i++) {
        if (algorithms[i].algo == g->algo) {
            words[count++] = str("--algorithm=%s", algorithms[i].name);
            if (g->algo == ALGO_INTERLEAVED || uses_clmul(g)) {
                words[count++] = str("--interleave=%u", g->interleave);
            }
        }
    }
    if (strcmp(g->name, "crc")) {
        words[count++] = str("--name=%s", g->name);
    }
    if (o->crc_type) {
        words[count++] = str("--crc-type='%s'", o->crc_type);
    }
    if (o->table_type) {
        words[count++] = str("--table-type='%s'", o->table_type);
    }
    if (g->test) {
        words[count++] = "--test";
    }

    for (i = 0; i < count; i++) {
        size_t len = strlen(words[i]);

        if (line + 1 + len > 70) {
            command = str("%s \\\n *     %s", command, words[i]);
            line = 4 + len;
        } else {
            command = str("%s %s", command, words[i]);
            line += 1 + len;
        }
    }
    return command;
}

static FILE *open_output(const char *dir, const char *name, const char *suffix)
{
    const char *path = str("%s/%s%s", dir, name, suffix);
    FILE *f = fopen(path, "w");
    if (!f) {
        fail("cannot write %s: %s", path, strerror(errno));
    }
    return f;
}

static void close_output(FILE *f)
{
    check_output_complete();
    if (fflush(f) || ferror(f) || (f != stdout && fclose(f))) {
        fail("write error: %s", strerror(errno));
    }
}

int main(int argc, char *argv[])
{
    struct options o;
    struct gen g;
    size_t i;

    memset(&o, 0, sizeof(o));
    o.algo = ALGO_BYTE;
    o.name = "crc";
    parse_args(&o, argc, argv);

    if (o.list_models) {
        list_models();
        return 0;
    }
    if (o.self_check) {
        return self_check();
    }

    memset(&g, 0, sizeof(g));
    current = &g;
    g.m = make_model(&o);
    g.algo = o.algo;
    if (g.algo == ALGO_XOR_FOLD) {
        g.fold = select_fold(&g.m);
    }
    if (o.interleave && g.algo != ALGO_INTERLEAVED && !uses_clmul(&g)) {
        usage_error("--interleave is only for interleaved, clmul and xor-fold");
    }
    g.interleave = o.interleave ? o.interleave : DEFAULT_INTERLEAVE;
    g.name = o.name;
    for (i = 0; g.name[i]; i++) {
        g.upper[i] = (char)toupper((unsigned char)g.name[i]);
    }
    snprintf(g.table, sizeof(g.table), "%s_table", g.name);
    g.tbits = g.m.width <= 8 ? 8 : g.m.width <= 16 ? 16 : g.m.width <= 32 ? 32 : 64;
    g.shift = g.tbits - g.m.width;
    g.tmask = width_mask(g.tbits);
    g.rust = o.rust;
    if (o.rust && (o.crc_type || o.table_type)) {
        usage_error("--crc-type and --table-type are only for C");
    }
    g.crc_type = o.rust ? str("u%u", g.tbits) : o.crc_type;
    g.custom_type = o.crc_type != NULL;
    g.custom_table = o.table_type != NULL;
    if (!g.crc_type) {
        static const char *types[] = { "uint8_t", "uint16_t", "uint32_t", "uint64_t" };
        g.crc_type = types[g.tbits == 8 ? 0 : g.tbits == 16 ? 1 : g.tbits == 32 ? 2 : 3];
    }
    g.tab_type = o.table_type ? o.table_type : g.crc_type;
    check_type("--crc-type", o.crc_type, g.tbits);
    check_type("--table-type", o.table_type, g.tbits);
    g.narrow = g.tbits < 32 || o.crc_type || o.table_type;
    g.test = o.test;
    g.stdout_mode = o.output == NULL;
    g.command = make_command(&g, &o);

    if (g.rust) {
        out = g.stdout_mode ? stdout : open_output(o.output, g.name, ".rs");
        emit_rust(&g);
        close_output(out);
    } else if (g.stdout_mode) {
        out = stdout;
        emit_header(&g);
        emit("\n");
        emit_source(&g);
        if (g.test) {
            emit("\n");
            emit_test(&g);
        }
        close_output(out);
    } else {
        out = open_output(o.output, g.name, ".h");
        emit_header(&g);
        close_output(out);
        out = open_output(o.output, g.name, ".c");
        emit_source(&g);
        close_output(out);
        if (g.test) {
            out = open_output(o.output, g.name, "_test.c");
            emit_test(&g);
            close_output(out);
        }
    }
    free_strings();
    free(out_line);
    return 0;
}
