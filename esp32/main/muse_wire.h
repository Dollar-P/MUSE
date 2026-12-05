#ifndef MUSE_WIRE_H
#define MUSE_WIRE_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>
#define MUSE_LINE_MAX 512
#define MUSE_MAX_NOTES 32
static inline uint32_t muse_hash(const char *s, size_t n) {
    uint32_t h=2166136261u; for(size_t i=0;i<n;i++) h=(h^(uint8_t)s[i])*16777619u; return h;
}
static inline bool muse_hex8(const char *s, uint32_t *out) {
    if(strlen(s)!=8) return false;
    uint32_t v=0; for(int i=0;i<8;i++){char c=s[i]; unsigned d;
        if(c>='0'&&c<='9') d=c-'0'; else if(c>='a'&&c<='f') d=c-'a'+10; else return false;
        v=(v<<4)|d; } *out=v; return true;
}
/* Append checksum and LF. Return complete wire length, or zero. */
static inline size_t muse_seal(char *s,size_t cap) {
    size_t n=strlen(s); if(n+12>cap) return 0;
    int k=snprintf(s+n,cap-n," *%08" PRIx32 "\n",muse_hash(s,n)); return k==11?n+11:0;
}
/* Input excludes LF; strip checksum after verifying. */
static inline bool muse_open(char *s) {
    size_t n=strlen(s); uint32_t h;
    if(n<11 || s[n-10]!=' ' || s[n-9]!='*' || !muse_hex8(s+n-8,&h) || h!=muse_hash(s,n-10)) return false;
    s[n-10]=0; return true;
}
static inline bool muse_uint(const char **p,uint32_t max,uint32_t *out) {
    const char *s=*p; uint32_t v=0; if(*s++!=' ' || *s<'0'||*s>'9') return false;
    while(*s>='0'&&*s<='9'){unsigned d=*s++-'0'; if(d>max||v>(max-d)/10u) return false; v=v*10u+d;}
    if(*s && *s!=' ') return false;
    *p=s; *out=v; return true;
}
/* Extract exact 8-digit transaction token, followed by end or a space. */
static inline bool muse_token(const char *s,uint32_t *id,const char **tail) {
    char hex[9]; if(strlen(s)<8 || (s[8]&&s[8]!=' ')) return false;
    memcpy(hex,s,8); hex[8]=0; if(!muse_hex8(hex,id)) return false; *tail=s+8; return true;
}
#endif
