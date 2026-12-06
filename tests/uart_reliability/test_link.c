#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "muse_link.h"
#include "muse_fsm.h"
#include "muse_wire.h"
extern volatile uint32_t muse_link_frames,muse_link_retries,muse_link_token,muse_link_rx_errors,muse_link_last_uart_error;
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *);
void HAL_UART_ErrorCallback(UART_HandleTypeDef *);
static UART_HandleTypeDef uart;
static uint8_t *rx;
static uint32_t now;
static char tx[512];
static unsigned plays;
static bool playing;
uint32_t HAL_GetTick(void){return now;}
HAL_StatusTypeDef HAL_UART_Receive_IT(UART_HandleTypeDef *u,uint8_t *p,uint16_t n){assert(n==1);rx=p;u->ErrorCode=0;return HAL_OK;}
HAL_StatusTypeDef HAL_UART_Transmit(UART_HandleTypeDef *u,uint8_t *p,uint16_t n,uint32_t ms){(void)u;(void)ms;assert(n<sizeof(tx));memcpy(tx,p,n);tx[n]=0;return HAL_OK;}
void Music_Stop(void){playing=false;}
void Music_SetSpeed(float s){(void)s;}
void Music_Update(void){}
bool Music_IsPlaying(void){return playing;}
bool Music_Play(const Note *n,size_t count){assert(count==2 && n[0].frequency==440);plays++;playing=true;return true;}
static void bytes(const char *s){for(;*s;s++){*rx=(uint8_t)*s;HAL_UART_RxCpltCallback(&uart);}Muse_LinkUpdate();}
static void frame(const char *body){char b[512];snprintf(b,sizeof(b),"\n%s",body);assert(muse_seal(b+1,sizeof(b)-1));bytes(b);}
static uint32_t hello_id(void){uint32_t id;assert(sscanf(tx,"\nHELLO %8" SCNx32,&id)==1);return id;}
int main(void){
    Muse_Init();assert(Muse_LinkInit(&uart)==HAL_OK);assert(Muse_RequestCapture());assert(Muse_LinkCapture());
    uint32_t hello=hello_id();now+=500;Muse_LinkUpdate();assert(hello_id()==hello && muse_link_retries==1);
    char ready[64];snprintf(ready,sizeof(ready),"READY %08" PRIx32 " 12345678",hello);
    bytes("garbage partial");frame(ready);assert(strstr(tx,"CAPTURE 12345678") && muse_link_token==0x12345678);
    now+=1000;Muse_LinkUpdate();assert(muse_link_retries==2 && strstr(tx,"CAPTURE 12345678"));
    frame("ACCEPTED 12345678");now+=1000;Muse_LinkUpdate();assert(muse_link_retries==2);
    frame("UPLOADED 11111111");assert(Muse_GetState()==MUSE_CAPTURING);
    frame("UPLOADED 12345678");assert(Muse_GetState()==MUSE_GENERATING && muse_link_frames==1 && strstr(tx,"UPLOAD_ACK"));
    frame("UPLOADED 12345678");assert(muse_link_frames==1 && strstr(tx,"UPLOAD_ACK"));
    uart.RxState=HAL_UART_STATE_READY;uart.ErrorCode=8;HAL_UART_ErrorCallback(&uart);assert(muse_link_rx_errors==1 && muse_link_last_uart_error==8);
    now+=65000;Muse_LinkUpdate();Muse_Update();assert(Muse_GetState()==MUSE_GENERATING);
    frame("MELODY 12345678 2 440 100 0 100");assert(Muse_GetState()==MUSE_PLAYING && plays==1 && muse_link_frames==2 && strstr(tx,"MELODY_ACK"));
    frame("MELODY 12345678 2 440 100 0 100");assert(plays==1 && muse_link_frames==2 && strstr(tx,"MELODY_ACK"));
    playing=false;Muse_Update();assert(Muse_GetState()==MUSE_IDLE);
    frame("MELODY 12345678 2 440 100 0 100");assert(plays==1 && strstr(tx,"MELODY_ACK"));
    assert(Muse_RequestCapture() && Muse_LinkCapture());assert(hello_id()!=hello);
    frame("MELODY 12345678 2 440 100 0 100");assert(plays==1 && Muse_GetState()==MUSE_CAPTURING);
    now+=MUSE_CAPTURE_TIMEOUT_MS;Muse_LinkUpdate();Muse_Update();assert(Muse_GetLastError()==MUSE_ERR_CAPTURE_TIMEOUT);
    now+=MUSE_ERROR_RECOVERY_MS;Muse_Update();assert(Muse_GetState()==MUSE_IDLE);
    assert(Muse_RequestCapture() && Muse_LinkCapture());
    snprintf(ready,sizeof(ready),"READY %08" PRIx32 " 87654321",hello_id());
    frame(ready);frame("ACCEPTED 87654321");frame("UPLOADED 87654321");
    frame("ERROR 12345678");assert(Muse_GetState()==MUSE_GENERATING);
    frame("ERROR 87654321");assert(Muse_GetState()==MUSE_ERROR && Muse_GetLastError()==MUSE_ERR_TRANSPORT);
    now+=MUSE_ERROR_RECOVERY_MS;Muse_Update();assert(Muse_GetState()==MUSE_IDLE && plays==1);
    assert(Muse_RequestCapture() && Muse_LinkCapture());
    snprintf(ready,sizeof(ready),"READY %08" PRIx32 " aabbccdd",hello_id());
    frame(ready);frame("ACCEPTED aabbccdd");frame("UPLOADED aabbccdd");
    now+=MUSE_GENERATION_TIMEOUT_MS;Muse_LinkUpdate();Muse_Update();assert(Muse_GetLastError()==MUSE_ERR_GENERATION_TIMEOUT);
    puts("PASS: review delay over old timeout, stale cancellation ignored, matching cancellation recovers, generation timeout");
    puts("PASS: handshake retry, capture retry, resync, wrong token, duplicate upload, RX error recovery, duplicate melody, next transaction, timeout");
}
