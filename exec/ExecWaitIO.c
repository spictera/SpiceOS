/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

void WaitIO(IORequest_t * __capability request) 
{
	if (!request) return;
	
	struct MsgPort * __capability port = request->io_Message.mn_ReplyPort;
	
	// Blockerande loop (eller mikrokärne-yield) tills meddelandet ligger på vår port
	while (1) 
	{
		// Enkel kontroll om noden har plockats bort eller ändrat typ (eller sök i MsgList)
		if (request->io_Message.mn_Node.ln_Type == NT_FREEMSG) 
		{
			break;
		}
		
		// Här gör vi vanligtvis en WaitPort(port) och kollar om vårt specifika meddelande kommit tillbaka
		// asm volatile("wfi"); 
	}
}

