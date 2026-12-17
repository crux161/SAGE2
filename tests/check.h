/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_TEST_CHECK_H
#define SAGE2_TEST_CHECK_H
#include <stdio.h>
#include <stdlib.h>
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #expr); \
    exit(EXIT_FAILURE); } } while (0)
#endif
