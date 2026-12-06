#include "muse_link.h"
#include "muse_fsm.h"
#include "muse_wire.h"

/* Single-producer (UART IRQ), single-consumer (main loop). */
#define RX_CAP 1024u
#define HELLO_RETRY_MS 500u
#define CAPTURE_RETRY_MS 1000u
static UART_HandleTypeDef *link;
static uint8_t rx_byte, ring[RX_CAP];
static volatile uint16_t head, tail;
static volatile uint32_t rx_drops;
static uint32_t seen_drops, token, seq, hello, last_tx;
static char line[MUSE_LINE_MAX];
static size_t used;
static bool discard, melody_accepted;
static Note notes[MUSE_MAX_NOTES];
enum { LINK_IDLE, LINK_HELLO, LINK_CAPTURE, LINK_ACCEPTED };
volatile uint32_t muse_link_phase, muse_link_retries, muse_link_ignored_frames;
volatile uint32_t muse_link_tx_errors, muse_link_last_uart_error, muse_link_uart_error_mask;
volatile uint32_t muse_link_frames, muse_link_bad_frames, muse_link_rx_errors;
volatile uint32_t muse_link_token;

HAL_StatusTypeDef Muse_LinkInit(UART_HandleTypeDef *uart) {
    if(!uart) return HAL_ERROR;
    link=uart; head=tail=0; rx_drops=seen_drops=0; used=0; discard=false;
    muse_link_phase=LINK_IDLE; melody_accepted=false;
    /* Discard stale RX/ORE from the peer's boot before arming the IRQ. */
    __HAL_UART_CLEAR_OREFLAG(link);
    return HAL_UART_Receive_IT(link,&rx_byte,1);
}
static void record_rx_error(uint32_t error) {
    if(error) {
        muse_link_last_uart_error=error;
        muse_link_uart_error_mask |= error;
    }
    muse_link_rx_errors++; rx_drops++;
}
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart) {
    if(huart!=link) return;
    /* F4 HAL rearming clears ErrorCode. Record it before rearming and
     * do not enqueue a byte already marked corrupt by the IRQ handler. */
    if(huart->ErrorCode) record_rx_error(huart->ErrorCode);
    else {
        uint16_t next=(uint16_t)((head+1u)%RX_CAP);
        if(next==tail) rx_drops++;
        else {ring[head]=rx_byte; head=next;}
    }
    if(HAL_UART_Receive_IT(link,&rx_byte,1)!=HAL_OK) rx_drops++;
}
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart) {
    if(huart!=link) return;
    record_rx_error(huart->ErrorCode);
    if(link->RxState==HAL_UART_STATE_READY) {
        __HAL_UART_CLEAR_OREFLAG(link);
        if(HAL_UART_Receive_IT(link,&rx_byte,1)!=HAL_OK) rx_drops++;
    }
}
/* A leading LF resynchronizes the peer even after a partial/stale line. */
static bool send_status(const char *kind, uint32_t id) {
    char cmd[64]; cmd[0]='\n';
    snprintf(cmd+1,sizeof(cmd)-1,"%s %08" PRIx32,kind,id);
    size_t n=muse_seal(cmd+1,sizeof(cmd)-1);
    bool ok=n && HAL_UART_Transmit(link,(uint8_t*)cmd,(uint16_t)(n+1),50)==HAL_OK;
    if(!ok) muse_link_tx_errors++;
    return ok;
}
static void request(void) {
    last_tx=HAL_GetTick();
    if(muse_link_phase==LINK_HELLO) (void)send_status("HELLO",hello);
    else if(muse_link_phase==LINK_CAPTURE) (void)send_status("CAPTURE",token);
}
bool Muse_LinkCapture(void) {
    if(!link) return false;
    hello=(HAL_GetTick()*2654435761u)^(++seq);
    token=0; muse_link_token=0; melody_accepted=false;
    muse_link_phase=LINK_HELLO;
    request(); /* Transient TX failure is retried within the FSM timeout. */
    return true;
}
static void handle(char *s) {
    if(!muse_open(s)){muse_link_bad_frames++;return;}
    uint32_t id; const char *p;
    MuseState state=Muse_GetState();
    if(!strncmp(s,"READY ",6)) {
        uint32_t grant;
        if(state==MUSE_CAPTURING && muse_link_phase==LINK_HELLO &&
           muse_token(s+6,&id,&p)&&id==hello&&*p==' '&&muse_hex8(p+1,&grant)) {
            token=grant; muse_link_token=token; muse_link_phase=LINK_CAPTURE;
            request(); return;
        }
    } else if(!strncmp(s,"ACCEPTED ",9)) {
        if(state==MUSE_CAPTURING && muse_link_phase==LINK_CAPTURE &&
           muse_token(s+9,&id,&p)&&!*p&&id==token) {
            muse_link_phase=LINK_ACCEPTED; return;
        }
    } else if(!strncmp(s,"UPLOADED ",9)) {
        if(muse_token(s+9,&id,&p)&&!*p&&id==token && muse_link_phase>=LINK_CAPTURE) {
            if(state==MUSE_CAPTURING && Muse_ImageUploaded()) {
                muse_link_frames++; muse_link_phase=LINK_ACCEPTED;
                (void)send_status("UPLOAD_ACK",id); return;
            }
            if(state==MUSE_GENERATING || state==MUSE_PLAYING || melody_accepted) {
                (void)send_status("UPLOAD_ACK",id); return;
            }
        }
    } else if(!strncmp(s,"ERROR ",6)) {
        if(muse_token(s+6,&id,&p)&&!*p&&id==token&&muse_link_phase>=LINK_CAPTURE &&
           (state==MUSE_CAPTURING || state==MUSE_GENERATING)) {
            muse_link_frames++; Muse_TransportFailed(); return;
        }
    } else if(!strncmp(s,"MELODY ",7)) {
        if(!muse_token(s+7,&id,&p)||id!=token) goto ignored;
        /* Lost ACK must not restart playback or modify its note buffer. */
        if(melody_accepted){(void)send_status("MELODY_ACK",id);return;}
        if(state!=MUSE_GENERATING) goto ignored;
        uint32_t count, total=0;
        if(!muse_uint(&p,MUSE_MAX_NOTES,&count)||count==0) goto bad;
        for(uint32_t i=0;i<count;i++) {
            uint32_t f,d;
            if(!muse_uint(&p,10000,&f)||(f&&f<20)||!muse_uint(&p,10000,&d)||!d) goto bad;
            total+=d; if(total>30000) goto bad;
            notes[i].frequency=(uint16_t)f; notes[i].duration=d;
        }
        if(*p) goto bad;
        if(Muse_MelodyReceived(notes,count)) {
            muse_link_frames++; melody_accepted=true;
            (void)send_status("MELODY_ACK",id);
        }
        return;
    bad: muse_link_bad_frames++; Muse_TransportFailed(); return;
    } else {muse_link_bad_frames++;return;}
ignored: muse_link_ignored_frames++;
}
void Muse_LinkUpdate(void) {
    /* Bound work per iteration, resync after corruption, and ignore empty LF. */
    for(unsigned i=0;i<512;i++) {
        if(seen_drops!=rx_drops){seen_drops=rx_drops;discard=true;used=0;}
        if(tail==head) break;
        uint8_t ch=ring[tail]; tail=(uint16_t)((tail+1u)%RX_CAP);
        if(ch=='\n') {
            if(!discard&&used){line[used]=0;handle(line);}
            used=0;discard=false;
        } else if(ch<32||ch>126||used>=sizeof(line)-1) discard=true;
        else if(!discard) line[used++]=(char)ch;
    }
    if(Muse_GetState()==MUSE_CAPTURING) {
        if((muse_link_phase==LINK_HELLO || muse_link_phase==LINK_CAPTURE) &&
           HAL_GetTick()-last_tx>=(muse_link_phase==LINK_HELLO?HELLO_RETRY_MS:CAPTURE_RETRY_MS) && Muse_StateElapsed()<MUSE_CAPTURE_TIMEOUT_MS) {
            muse_link_retries++; request();
        }
    } else if(Muse_GetState()==MUSE_ERROR || Muse_GetState()==MUSE_IDLE) {
        /* Keep accepted token for duplicate melody ACK until next capture. */
        if(!melody_accepted) muse_link_phase=LINK_IDLE;
    }
}
