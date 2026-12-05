/* Only this worker touches network.library; LVGL remains on the Workbench task.
 * Ports transfer ownership of the single job and its output buffer. */
#include "fetch.h"
#include "libraries/network_library.h"
#include "libraries/dos_library.h"
#include "certs/roots.h"
#include <proto/exec.h>
#include <exec/execbase.h>
#include <string.h>
typedef struct FetchJob { Message_t message;char url[HTTP_URL_SIZE],document_url[HTTP_URL_SIZE];HttpScriptHeaders headers;char *body;size_t capacity; HttpResult result;int network_error,image;BrowserBitmap *bitmap; } FetchJob;
static FetchJob job;
static char *encoded;
static size_t encoded_capacity;
static MessagePort_t *requests,*replies;
static Task_t task={.tc_Name="browser.fetch"};
static _Alignas(16) uint8_t stack[32768];
static int busy,started;
static NetworkLibrary_t *network;
static uint64_t connection;
static uint32_t deadline;

extern void uart_puts(const char *);
static uint32_t Now(void){uint64_t ticks;__asm__ volatile("rdtime %0":"=r"(ticks));return ticks/10000;}
static uint32_t Remaining(void){int32_t n=(int32_t)(deadline-Now());return n>0?(uint32_t)n:0;}
static int Request(NetworkingRequest_t *request)
{
    uint32_t left=Remaining();if(!left)return HTTP_ETIMEOUT;
    request->timeout_ms=left<15000?left:15000;
    int result=network->Request(request);
    if(result){
        job.network_error=result;
        if(result==NET_ETLS){
            char text[12]="0x00000000";unsigned value=(unsigned)request->tls_error;
            for(unsigned i=0;i<8;i++)text[9-i]="0123456789abcdef"[(value>>(i*4))&15];
            uart_puts("Browser: TLS error ");uart_puts(text);uart_puts("\r\n");
        }
        return result==NET_ETIMEOUT?HTTP_ETIMEOUT:HTTP_EIO;}
    return 0;
}
static int Trust(const char **pem,size_t *length,void **allocation)
{
    *allocation=NULL;*pem=browser_roots;*length=sizeof(browser_roots)-1;
    DOSLibrary_t *dos=(DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);
    if(!dos)return 0;
    DOSFile_t *file=dos->OpenFile("SYS/Prefs/browser-ca.pem",DOS_MODE_READ);
    if(!file){CloseLibrary(&dos->library);return 0;}
    int64_t n=dos->SeekFile(file,0,2);int ok=n>0&&n<=NET_MAX_CA&&dos->SeekFile(file,0,0)==0;
    char *copy=ok?AllocVec(n+1,MEMF_ANY):NULL;
    if(ok)ok=copy&&dos->ReadFile(file,copy,n)==n;
    dos->CloseFile(file);CloseLibrary(&dos->library);
    if(!ok){if(copy)FreeVec(copy);job.network_error=NET_ETLS;return HTTP_EIO;}
    copy[n]=0;*pem=copy;*length=n;*allocation=copy;return 0;
}
static int Connect(void *unused,const HttpURL *url)
{
    (void)unused;NetworkingRequest_t r={.operation=NET_OP_CONNECT,.port=url->port};
    memcpy(r.hostname,url->host,strlen(url->host)+1);
    void *ca_allocation=NULL;
    if(url->tls){const char *pem;size_t length;int e=Trust(&pem,&length,&ca_allocation);if(e)return e;r.flags=NET_FLAG_TLS;r.ca_pem=pem;r.ca_length=length;}
    int e=Request(&r);if(ca_allocation)FreeVec(ca_allocation);
    if(!e){connection=r.connection;if(url->tls){uart_puts("Browser: verified HTTPS connection to ");uart_puts(url->host);uart_puts("\r\n");}}
    return e;
}
static int Read(void *unused,void *data,size_t length)
{(void)unused;NetworkingRequest_t r={.operation=NET_OP_READ,.connection=connection,.buffer=data,.length=length};int e=Request(&r);return e?e:(int)r.transferred;}
static int Write(void *unused,const void *data,size_t length)
{(void)unused;NetworkingRequest_t r={.operation=NET_OP_WRITE,.connection=connection,.buffer=(void *)data,.length=length};int e=Request(&r);return e?e:(int)r.transferred;}
static void Close(void *unused)
{
    (void)unused;if(!connection||!network)return;
    NetworkingRequest_t r={.operation=NET_OP_CLOSE,.connection=connection,.timeout_ms=1000};
    network->Request(&r);connection=0;
}
static int ReserveBuffer(void *unused,int compressed,char **buffer,size_t *capacity,size_t minimum)
{
    (void)unused;
    size_t next=*capacity?*capacity:HTTP_BODY_LIMIT;
    while(next<minimum){if(next>(SIZE_MAX-1)/2){next=minimum;break;}next*=2;}
    if(next==SIZE_MAX||(job.image==5&&next>1024u*1024u))return HTTP_ELIMIT;
    char *copy=AllocVec(next+1,MEMF_ANY);
    if(!copy)return HTTP_ELIMIT;
    if(*buffer){memcpy(copy,*buffer,*capacity);FreeVec(*buffer);}
    *buffer=copy;*capacity=next;
    if(compressed){encoded=copy;encoded_capacity=next;}
    else{job.body=copy;job.capacity=next;}
    return 0;
}
static void Worker(void)
{
    for(;;) {
        WaitPort(requests);Message_t *message;
        while((message=GetMsg(requests))) {
            if(message!=&job.message){ReplyMsg(message);continue;}
            job.network_error=0;deadline=Now()+45000;
            network=(NetworkLibrary_t *)OpenLibrary(NETWORK_LIBRARY_NAME,NETWORK_LIBRARY_VERSION);
            if(!network){memset(&job.result,0,sizeof(job.result));job.result.error=HTTP_EIO;job.network_error=NET_ENOTREADY;}
            else {
                HttpTransport io={.script=job.image==4,.image=job.image==1,.stylesheet=job.image==2,.font=job.image==3,.connect=Connect,.read=Read,.write=Write,.close=Close,.encoded=(unsigned char *)encoded,.encoded_capacity=encoded_capacity,.reserve=ReserveBuffer};
                if(job.image==5)HttpFetchScriptData(&io,job.url,job.document_url,&job.headers,job.body,job.capacity,&job.result);
                else HttpFetch(&io,job.url,job.body,job.capacity,&job.result);
                if(job.image==1&&!job.result.error){job.bitmap=BrowserImageDecode(job.body,job.result.length);if(!job.bitmap)job.result.error=HTTP_ECONTENT;}
                job.body[job.result.length<=job.capacity?job.result.length:0]=0;
                CloseLibrary(&network->library);network=NULL;
            }
            ReplyMsg(message);
        }
    }
}
static int StartRequest(const char *url,int image,const char *document_url,const HttpScriptHeaders *headers)
{
    if(busy||strlen(url)>=sizeof(job.url)||(document_url&&strlen(document_url)>=sizeof(job.document_url)))return 0;
    if(!started) {
        requests=CreateMsgPort();replies=CreateMsgPort();
        if(!requests||!replies){if(requests)DeleteMsgPort(requests);if(replies)DeleteMsgPort(replies);requests=replies=NULL;return 0;}
        if(!AddTask(&task,Worker,stack,sizeof(stack),3)){DeleteMsgPort(requests);DeleteMsgPort(replies);requests=replies=NULL;return 0;}
        started=1;
    }
    BrowserImageFree(job.bitmap);
    if(job.body)FreeVec(job.body);
    if(encoded)FreeVec(encoded);
    encoded=NULL;encoded_capacity=0;
    memset(&job,0,sizeof(job));
    job.image=image;
    if(document_url)strcpy(job.document_url,document_url);
    if(headers)job.headers=*headers;
    if(ReserveBuffer(NULL,0,&job.body,&job.capacity,HTTP_BODY_LIMIT)||
       ReserveBuffer(NULL,1,&encoded,&encoded_capacity,HTTP_ENCODED_LIMIT))return 0;
    strcpy(job.url,url);job.message.reply_port=replies;
    busy=1;if(!PutMsg(requests,&job.message)){busy=0;return 0;}return 1;
}
int BrowserFetchBusy(void){return busy;}
int BrowserFetchPoll(const HttpResult **result,const char **body,const char **error)
{
    if(!busy||!GetMsg(replies))return 0;
    busy=0;*result=&job.result;*body=job.body;*error=HttpErrorText(job.result.error);
    switch(job.network_error){case NET_ETLS:*error="TLS verification/handshake failed. Check the certificate trust store and system date.";break;case NET_EDNS:*error="DNS lookup failed.";break;case NET_ENOTREADY:*error="Networking is not ready; wait for DHCP, then retry.";break;case NET_ETIMEOUT:*error="Network request timed out.";break;}
    return 1;
}

static int Start(const char *url,int kind){return StartRequest(url,kind,NULL,NULL);}
int BrowserFetchStart(const char *url){return Start(url,0);}
int BrowserFetchDataStart(const char *url,const char *document_url,const HttpScriptHeaders *headers)
{return StartRequest(url,5,document_url,headers);}
int BrowserFetchImageStart(const char *url){return Start(url,1);}
BrowserBitmap *BrowserFetchTakeImage(void){BrowserBitmap *p=job.bitmap;job.bitmap=NULL;return p;}

int BrowserFetchStyleStart(const char *url){return Start(url,2);}
int BrowserFetchFontStart(const char *url){return Start(url,3);}

int BrowserFetchScriptStart(const char *url){return Start(url,4);}
