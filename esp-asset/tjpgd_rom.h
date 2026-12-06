#pragma once
#include <stdint.h>
typedef unsigned int UINT;
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef long LONG;
typedef enum { JDR_OK, JDR_INTR, JDR_INP, JDR_MEM1, JDR_MEM2, JDR_PAR,
               JDR_FMT1, JDR_FMT2, JDR_FMT3 } JRESULT;
typedef struct { WORD left, right, top, bottom; } JRECT;
typedef struct JDEC JDEC;
struct JDEC {
  UINT dctr; BYTE *dptr, *inbuf; BYTE dmsk, scale, msx, msy, qtid[3];
  short dcv[3]; WORD nrst; UINT width, height;
  BYTE *huffbits[2][2]; WORD *huffcode[2][2]; BYTE *huffdata[2][2];
  LONG *qttbl[4]; void *workbuf; BYTE *mcubuf, *pool; UINT sz_pool;
  UINT (*infunc)(JDEC *, BYTE *, UINT); void *device;
};
JRESULT jd_prepare(JDEC *, UINT (*)(JDEC *, BYTE *, UINT), void *, UINT, void *);
JRESULT jd_decomp(JDEC *, UINT (*)(JDEC *, void *, JRECT *), BYTE);
