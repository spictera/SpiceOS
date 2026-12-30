#include "libraries/network_library.h"
#include "libraries/device_library.h"
#include "services/service_internal.h"
#include "services/notification.h"
#include <devices/virtio.block/block.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include <string.h>
#include "network_fixture.h"
extern void uart_puts(const char *);
static NetworkLibrary_t *network;
static volatile uint32_t other_stage;
static uint64_t shared_handle;
#define CHECK(test) do {if(!(test)){uart_puts("NETWORK TEST FAILED: " #test "\r\n");return 0;}}while(0)
static uint32_t Now(void) {uint64_t t;__asm__ volatile("rdtime %0":"=r"(t));return t/10000;}
static int Connect(uint16_t port,const char *ca,uint64_t *handle)
{
    NetworkingRequest_t r={.operation=NET_OP_CONNECT,.port=port,.timeout_ms=60000};
    memcpy(r.hostname,"10.0.2.2",9);
    if(ca){r.flags=NET_FLAG_TLS;r.ca_pem=ca;r.ca_length=strlen(ca);}
    int result=network->Request(&r);*handle=r.connection;
    return result;
}
static int Echo(uint16_t port,const char *ca)
{
    uint64_t handle;
    CHECK(Connect(port,ca,&handle)==NET_OK && handle);
    char send[]="NETTEST\n",received[sizeof(send)-1];
    NetworkingRequest_t r={.operation=NET_OP_READ,.connection=handle,.buffer=received,.length=sizeof(received)};
    r.buffer=__builtin_cheri_perms_and(received,__CHERI_CAP_PERMISSION_PERMIT_LOAD__);
    CHECK(network->Request(&r)==NET_EINVAL);
    r=(NetworkingRequest_t){.operation=NET_OP_WRITE,.connection=handle,.buffer=send,.length=sizeof(send)-1};
    CHECK(network->Request(&r)==NET_OK && r.transferred==sizeof(send)-1);
    size_t used=0;
    while(used<sizeof(received)) {
        r=(NetworkingRequest_t){.operation=NET_OP_READ,.connection=handle,.buffer=received+used,.length=sizeof(received)-used};
        CHECK(network->Request(&r)==NET_OK && r.transferred>0);
        used+=r.transferred;
    }
    CHECK(!memcmp(send,received,sizeof(received)));
    if(!ca) {
        shared_handle=handle;__atomic_store_n(&other_stage,1,__ATOMIC_RELEASE);WakeWord(&other_stage,1);
        uint32_t wait=Now();
        while(__atomic_load_n(&other_stage,__ATOMIC_ACQUIRE)==1 && Now()-wait<10000){uint64_t ticks;__asm__ volatile("rdtime %0":"=r"(ticks));WaitWordUntil(&other_stage,1,ticks+1000000); }
        CHECK(other_stage==2);
    }
    r=(NetworkingRequest_t){.operation=NET_OP_CLOSE,.connection=handle};
    CHECK(network->Request(&r)==NET_OK);
    CHECK(network->Request(&r)==NET_EACCESS);
    return 1;
}
static int DriverMappings(void)
{
    DeviceLibrary_t *devices=(DeviceLibrary_t *)OpenLibrary(DEVICE_LIBRARY_NAME,DEVICE_LIBRARY_VERSION);
    CHECK(devices);
    const struct {uint32_t id;const char *name;} expected[]={
        {1,"virtio.network"},{2,"virtio.block"},{4,"virtio.entropy"},{16,"virtio.gpu"},{18,"virtio.input"}
    };
    for(size_t i=0;i<sizeof(expected)/sizeof(expected[0]);i++) {
        const DeviceInfo_t *device=devices->FindDeviceByDriver(expected[i].name,0);
        CHECK(device && device->hardware_id==expected[i].id && device->driver_directory);
        CHECK(!strcmp(device->driver_name,expected[i].name));
        CHECK(!strncmp(device->driver_directory,"devices/",8));
    }
    CHECK(devices->FindDeviceByDriver("virtio.input",1));
    CHECK(!devices->FindDeviceByDriver("virtio.input",2));
    CHECK(!devices->FindDeviceByDriver("virtio.unknown",0));
    CHECK(devices->FindDeviceByDriver("platform.serial",0));
    CHECK(devices->FindDeviceByDriver("platform.rtc",0));
    const DeviceInfo_t *block=devices->FindDeviceByDriver("virtio.block",0);
    MessagePort_t *port=CreateMsgPort();CHECK(port);
    IORequest_t *io=CreateIORequest(port);CHECK(io);
    const char *names[]={VIRTIO_BLOCK_DRIVER_NAME,"virtioblock.device",block->name};
    unsigned char sector[512];
    for(size_t i=0;i<3;i++) {
        CHECK(OpenDevice(names[i],0,io,0)==DEVICE_OK);
        io->command=IO_CMD_READ;io->offset=0;io->length=sizeof(sector);io->data=sector;
        CHECK(DoIO(io)==DEVICE_OK && io->actual==sizeof(sector));
        CHECK(!memcmp(sector,"SASOSFS",7));
        CHECK(CloseDevice(io)==DEVICE_OK);
    }
    CHECK(OpenDevice(VIRTIO_BLOCK_DRIVER_NAME,1,io,0)==DEVICE_ENODEV);
    CHECK(DeleteIORequest(io) && DeleteMsgPort(port));
    CloseLibrary(&devices->library);
    uart_puts("NETWORK TEST: automatic driver bindings and canonical/legacy/physical block I/O passed\r\n");
    return 1;
}
static int CheckServiceLookups(void)
{
    Service_t *fs = FindService("filesystem.service");
    Service_t *net = FindService("networking.service");
    Service_t *notifications = FindService(NOTIFICATION_SERVICE_NAME);
    CHECK(fs && net && notifications && fs != net && net != notifications && fs != notifications);
    CHECK(fs->port && net->port && notifications->port);
    for (unsigned i = 0; i < 4096; ++i) {
        CHECK(FindService("filesystem.service") == fs);
        CHECK(FindService("networking.service") == net);
        CHECK(FindService(NOTIFICATION_SERVICE_NAME) == notifications);
    }
    return 1;
}

static int Run(void)
{
    static Service_t temporary = { .name = "registry-test.service" };
    static Service_t duplicate = { .name = "filesystem.service" };
    CHECK(CheckServiceLookups());
    CHECK(!FindService(NULL) && !FindService(temporary.name));
    CHECK(ServiceRegistryAdd(&duplicate) == SERVICE_EEXIST);
    CHECK(ServiceRegistryAdd(&temporary) == SERVICE_OK);
    CHECK(FindService(temporary.name) == &temporary);
    ServiceRegistryRemove(&temporary);
    CHECK(!FindService(temporary.name));
    uart_puts("NETWORK TEST: service lookups and startup rollback passed\r\n");
    CHECK(DriverMappings());
    network=(NetworkLibrary_t *)OpenLibrary(NETWORK_LIBRARY_NAME,NETWORK_LIBRARY_VERSION);
    CHECK(network);
    NetworkingRequest_t r={.operation=NET_OP_STATUS};
    uint32_t start=Now();int status;
    do {status=network->Request(&r);if(Now()-start>20000)break;}while(status==NET_ENOTREADY);
    if(status!=NET_OK) {
        char code[4]={'-',(char)('0'+(-status)%10),'\r','\n'};
        uart_puts("NETWORK TEST status error: ");
        char text[5]={code[0],code[1],code[2],code[3],0};uart_puts(text);
    }
    CHECK(status==NET_OK && r.config.address[0]==10 && r.config.dns[0]==10);
    uart_puts("NETWORK TEST: status/DHCP passed\r\n");
    r=(NetworkingRequest_t){.operation=NET_OP_SET_DNS,.port=TEST_DNS_PORT};
    r.config.dns[0]=10;r.config.dns[1]=0;r.config.dns[2]=2;r.config.dns[3]=2;
    CHECK(network->Request(&r)==NET_OK);
    r=(NetworkingRequest_t){.operation=NET_OP_RESOLVE,.timeout_ms=5000};
    memcpy(r.hostname,"nettest.invalid",16);
    CHECK(network->Request(&r)==NET_OK && r.resolved[0]==10 && r.resolved[3]==2);
    uart_puts("NETWORK TEST: DNS passed\r\n");
    r=(NetworkingRequest_t){.operation=NET_OP_RESOLVE,.timeout_ms=200};
    memcpy(r.hostname,"timeout.nettest.invalid",24);
    MessagePort_t *reply=CreateMsgPort();CHECK(reply);
    CHECK(network->RequestWithReply(&r,NULL)==NET_EINVAL);
    CHECK(network->RequestWithReply(&r,reply)==NET_ETIMEOUT);
    for (unsigned i=0;i<32;i++) {
        r=(NetworkingRequest_t){.operation=NET_OP_STATUS};
        CHECK(network->RequestWithReply(&r,reply)==NET_OK);
        CHECK(r.config.address[0]==10 && !r.message.queued && !GetMsg(reply));
    }
    NetworkingRequest_t pending[4] = {0};
    CHECK(network->Submit(&pending[0],NULL)==NET_EINVAL);
    for (unsigned i=0;i<4;i++) {
        pending[i].operation=NET_OP_STATUS;
        CHECK(network->Submit(&pending[i],reply)==NET_OK);
    }
    unsigned seen=0;
    while (seen!=15) {
        WaitPort(reply);
        Message_t *message=GetMsg(reply);
        unsigned i=0;
        while (i<4 && message!=&pending[i].message) ++i;
        CHECK(i<4 && !(seen & (1u<<i)));
        seen|=1u<<i;
        CHECK(pending[i].result==NET_OK && pending[i].config.address[0]==10);
    }
    CHECK(!GetMsg(reply));
    uart_puts("NETWORK TEST: asynchronous reply queue passed\r\n");
    CHECK(DeleteMsgPort(reply));
    uart_puts("NETWORK TEST: private reply port reuse after timeout passed\r\n");
    CHECK(Echo(TEST_PLAIN_PORT,NULL));
    uart_puts("NETWORK TEST: TCP, invalid buffers, stale handles and timeout passed\r\n");
    CHECK(Echo(TEST_TLS_PORT,test_ca));
    uart_puts("NETWORK TEST: verified TLS echo passed\r\n");
    uint64_t handle,held;
    CHECK(Connect(TEST_TLS_PORT,test_ca,&held)==NET_OK && held);
    CHECK(Echo(TEST_TLS_PORT,test_ca));
    CHECK(Connect(TEST_TLS_PORT,test_wrong_ca,&handle)==NET_ETLS && !handle);
    CHECK(Connect(TEST_TLS_PORT,"not a certificate",&handle)==NET_ETLS && !handle);
    CHECK(Echo(TEST_TLS_PORT,test_ca));
    r=(NetworkingRequest_t){.operation=NET_OP_CLOSE,.connection=held};
    CHECK(network->Request(&r)==NET_OK);
    uart_puts("NETWORK TEST: concurrent trust bundle isolation passed\r\n");
    CHECK(Connect(TEST_TLS_PORT,test_wrong_ca,&handle)==NET_ETLS && !handle);
    CHECK(Connect(TEST_WRONG_NAME_PORT,test_ca,&handle)==NET_ETLS && !handle);
    CHECK(Connect(TEST_EXPIRED_PORT,test_ca,&handle)==NET_ETLS && !handle);
    uart_puts("NETWORK TEST: untrusted CA, hostname and expired certificate rejected\r\n");
    CloseLibrary(&network->library);
    return 1;
}
void NetworkSelfTestTask(void)
{ if(Run())uart_puts("NETWORK TEST PASSED\r\n"); }

static int OtherClient(void)
{
    CHECK(CheckServiceLookups());
    while(__atomic_load_n(&other_stage,__ATOMIC_ACQUIRE)==0)WaitWord(&other_stage,0);
    __asm__ volatile("fence rw,rw":::"memory");
    NetworkLibrary_t *lib=(NetworkLibrary_t *)OpenLibrary(NETWORK_LIBRARY_NAME,NETWORK_LIBRARY_VERSION);
    CHECK(lib);
    NetworkingRequest_t r={.operation=NET_OP_CLOSE,.connection=shared_handle};
    CHECK(lib->Request(&r)==NET_EACCESS);
    r=(NetworkingRequest_t){.operation=NET_OP_SET_SETTINGS,.flags=NET_SETTING_DHCP};
    CHECK(lib->Request(&r)==NET_EACCESS);
    r=(NetworkingRequest_t){.operation=NET_OP_SET_DNS,.port=53};
    r.config.dns[0]=10;r.config.dns[2]=2;r.config.dns[3]=2;
    CHECK(lib->Request(&r)==NET_EACCESS);
    CloseLibrary(&lib->library);
    return 1;
}
void NetworkOtherClientTask(void)
{
    int passed=OtherClient();
    __atomic_store_n(&other_stage,passed?2:3,__ATOMIC_RELEASE);WakeWord(&other_stage,1);
}
