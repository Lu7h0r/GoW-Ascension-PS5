/* ld_memcmp (rsx_live_draw.c) against the C library's memcmp: random lengths, places and differences. run_rsx_v108.sh cuts the function out
 * of the renderer's source into ld_memcmp_cut.h. */
#include <immintrin.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "ld_memcmp_cut.h"

static int sg(int x){return (x>0)-(x<0);}
int main(void){ static unsigned char a[4200],b[4200]; unsigned long long bad=0,eq=0,N=0; srand(5);
for(int r=0;r<3000000;r++){ int n=rand()%(r%5?90:4000), o=rand()%17, q=rand()%23; if(r%5) {} for(int i=0;i<n;i+=1+(n>300?37:0)) a[o+i]=rand(); memcpy(b+q,a+o,n); int k=rand()%4; while(k--&&n) b[q+rand()%n]^=1<<(rand()%8);
 int x=memcmp(a+o,b+q,n), y=ld_memcmp(a+o,b+q,n); if(sg(x)!=sg(y)) bad++; if(!x) eq++; N++; } printf("%llu compares, %llu equal, %llu wrong\n",N,eq,bad); return bad!=0; }
