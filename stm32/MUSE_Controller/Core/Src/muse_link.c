#include "muse_link.h"
#include "muse_fsm.h"
#include "muse_wire.h"

/* Single-producer (UART IRQ), single-consumer (main loop). */
#define RX_CAP 1024u
static UART_HandleTypeDef *link;
static uint8_t rx_byte, ring[RX_CAP];
static volatile uint16_t head, tail;
static volatile uint32_t rx_drops;
static uint32_t seen_drops, token, seq;
static char line[MUSE_LINE_MAX];
static size_t used;
static bool discard;
static Note notes[MUSE_MAX_NOTES]; /* lifetime extends through playback */
volatile uint32_t muse_link_frames, muse_link_bad_frames, muse_link_rx_errors;
volatile uint32_t muse_link_token;

HAL_StatusTypeDef Muse_LinkInit(UART_HandleTypeDef *uart) {
    if(!uart) return HAL_ERROR;
    link=uart; head=tail=0; rx_drops=seen_drops=0; used=0; discard=false;
    return HAL_UART_Receive_IT(link,&rx_byte,1);
}
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart) {
    if(huart!=link) return;
    uint16_t next=(uint16_t)((head+1u)%RX_CAP);
    if(next==tail) rx_drops++;
    else {ring[head]=rx_byte; head=next;}
    if(HAL_UART_Receive_IT(link,&rx_byte,1)!=HAL_OK) rx_drops++;
}
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart) {
    if(huart!=link) return;
    muse_link_rx_errors++; rx_drops++;
    /* HAL may already have rearmed nonfatal error reception. */
    if(link->RxState==HAL_UART_STATE_READY)
        (void)HAL_UART_Receive_IT(link,&rx_byte,1);
}
bool Muse_LinkCapture(void) {
    if(!link) return false;
    token=(HAL_GetTick()*2654435761u)^(++seq);
    muse_link_token=token;
    char cmd[64]; snprintf(cmd,sizeof(cmd),"CAPTURE %08" PRIx32,token);
    size_t n=muse_seal(cmd,sizeof(cmd));
    return n && HAL_UART_Transmit(link,(uint8_t*)cmd,(uint16_t)n,20)==HAL_OK;
}
static void handle(char *s) {
    if(!muse_open(s)){muse_link_bad_frames++;return;}
    uint32_t id; const char *p;
    if(!strncmp(s,"UPLOADED ",9)) {
        if(muse_token(s+9,&id,&p)&&!*p&&id==token&&Muse_GetState()==MUSE_CAPTURING){muse_link_frames++;Muse_ImageUploaded();}
    } else if(!strncmp(s,"ERROR ",6)) {
        if(muse_token(s+6,&id,&p)&&!*p&&id==token){muse_link_frames++;Muse_TransportFailed();}
    } else if(!strncmp(s,"MELODY ",7)) {
        if(!muse_token(s+7,&id,&p)||id!=token||Muse_GetState()!=MUSE_GENERATING) return;
        uint32_t count, total=0;
        if(!muse_uint(&p,MUSE_MAX_NOTES,&count)||count==0) goto bad;
        for(uint32_t i=0;i<count;i++) {
            uint32_t f,d;
            if(!muse_uint(&p,10000,&f)||(f&&f<20)||!muse_uint(&p,10000,&d)||!d) goto bad;
            total+=d; if(total>30000) goto bad;
            notes[i].frequency=(uint16_t)f; notes[i].duration=d;
        }
        if(*p) goto bad;
        muse_link_frames++; (void)Muse_MelodyReceived(notes,count); return;
    bad: muse_link_bad_frames++; Muse_TransportFailed();
    } else muse_link_bad_frames++;
}
void Muse_LinkUpdate(void) {
    /* Bound work per main-loop iteration, and resync after RX corruption. */
    for(unsigned i=0;i<256;i++) {
        if(seen_drops!=rx_drops){seen_drops=rx_drops;discard=true;used=0;}
        if(tail==head) break;
        uint8_t ch=ring[tail]; tail=(uint16_t)((tail+1u)%RX_CAP);
        if(ch=='\n') {
            if(!discard&&used){line[used]=0;handle(line);}
            used=0;discard=false;
        } else if(ch<32||ch>126||used>=sizeof(line)-1) discard=true;
        else if(!discard) line[used++]=(char)ch;
    }
}
