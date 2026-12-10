#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libaec.h>
#include "grib2.h"

//---------------------------------------------------------------------------
// Unpack a data field packed with the CCSDS recommended lossless compression
// algorithm (GRIB2 Data Representation Template 5.42).
//
// The layout of idrstmpl is:
//   [0] reference value  (IEEE 32-bit float)
//   [1] binary scale factor
//   [2] decimal scale factor
//   [3] number of bits per value
//   [4] original field type
//   [5] CCSDS compression options mask (libaec flags)
//   [6] CCSDS block size
//   [7] CCSDS reference sample interval
//---------------------------------------------------------------------------
g2int aecunpack(unsigned char *cpack, g2int len, g2int *idrstmpl,
                g2int ndpts, g2float *fld)
{
    struct aec_stream strm;
    g2int *ifld = 0;
    g2int j, nbits, nbytes, ctemplen, ret;
    g2float ref, bscale, dscale;
    unsigned char *ctemp = 0;

    rdieee(idrstmpl, &ref, 1);
    bscale = int_power(2.0, idrstmpl[1]);
    dscale = int_power(10.0, -idrstmpl[2]);
    nbits  = idrstmpl[3];

    // A constant field carries the reference value at each grid point.
    if (nbits == 0) {
        for (j = 0; j < ndpts; j++)
            fld[j] = ref * dscale;
        return 0;
    }

    ifld = (g2int *)calloc(ndpts ? ndpts : 1, sizeof(g2int));
    if (ifld == 0) {
        fprintf(stderr, "aecunpack: memory allocation error.\n");
        return 1;
    }

    // The AEC stream is decoded into byte-aligned samples. 3-byte samples
    // are padded to 4 bytes by libaec, hence the nbytes adjustment below.
    nbytes = (nbits + 7) / 8;
    if (nbytes == 3)
        nbytes = 4;
    ctemplen = nbytes * ndpts;
    ctemp = (unsigned char *)malloc(ctemplen ? ctemplen : 1);
    if (ctemp == 0) {
        fprintf(stderr, "aecunpack: memory allocation error.\n");
        free(ifld);
        return 1;
    }

    memset(&strm, 0, sizeof(strm));
    strm.bits_per_sample = nbits;
    strm.block_size      = idrstmpl[6];
    strm.rsi             = idrstmpl[7];
    strm.flags           = idrstmpl[5];
    strm.next_in         = cpack;
    strm.avail_in        = (size_t)len;
    strm.next_out        = ctemp;
    strm.avail_out       = (size_t)ctemplen;

    ret = aec_buffer_decode(&strm);
    if (ret != AEC_OK) {
        fprintf(stderr, "aecunpack: libaec decoder error %d.\n", ret);
        free(ctemp);
        free(ifld);
        return 1;
    }

    // gbits works on bit offsets; the decoded buffer is byte-aligned.
    gbits(ctemp, ifld, 0, nbytes * 8, 0, ndpts);

    for (j = 0; j < ndpts; j++)
        fld[j] = (((g2float)ifld[j] * bscale) + ref) * dscale;

    free(ctemp);
    free(ifld);
    return 0;
}
