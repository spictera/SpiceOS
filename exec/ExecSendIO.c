

void SendIO(IORequest_t * __capability request) 
{
	if (!request) return;

	request->io_Message.mn_Node.ln_Type = NT_REPLYMSG;
	request->io_Flags &= ~IOF_QUICK;
	
	DeviceLibraryHeader_t * __capability dev = (DeviceLibraryHeader_t * __capability)request->io_Device;
	
	dev->BeginIO(request);
}
