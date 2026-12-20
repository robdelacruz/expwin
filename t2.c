#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <limits.h>
#include <assert.h>
#include <ctype.h>
#include <time.h>

#include "clib.h"

int main(int argc, char *argv) {
    char sdate[ISO_DATE_LEN + HHMMSS_TIME_LEN +2];

    time_t d1 = date_from_caltime(2026,1,1, 0,30,12);
    time_t d2 = date_from_caltime(2026,11,31, 23,50,-1);

    date_strftime(d1, "%F", sdate, sizeof(sdate));
    printf("d1: %s\n", sdate);
    date_strftime(d2, "%F", sdate, sizeof(sdate));
    printf("d2: %s\n", sdate);

    date_strftime(d1, "%Y-%m-%dT%H:%M:%S", sdate, sizeof(sdate));
    printf("d1: %s\n", sdate);
    date_strftime(d2, "%Y-%m-%dT%H:%M:%S", sdate, sizeof(sdate));
    printf("d2: %s\n", sdate);

    return 0;
}

