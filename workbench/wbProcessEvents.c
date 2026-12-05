#include "mui_cheri.h"
#include "mui_events.h"
#include <stdio.h>

/* Metod för att distribuera inmatning till en widget */
#define MUIM_HandleEvent 0x00000003

struct MUIP_HandleEvent {
	MsgBase   Base;
	MUI_Event Event;
};

// Enkel funktion för att simulera en "Hit Test" (Kolla om musen är över en knapp)
bool Widget_HitTest(MUI_Object widget, int32_t x, int32_t y) 
{
	// I en riktig implementation läser den widgetens lagrade bounds (X, Y, Bredd, Höjd)
	// CHERI skyddar dessa data från att korrumperas av andra trådar.
	return true; 
}

/* Applikationens event-processor (Körs inuti NewInput-metoden) */
void Application_ProcessEvents(MUI_Object app, MUI_EventQueue * __capability queue) 
{
	if (!queue) return;

	// Töm kön på alla inkomna events som grafikservern har tryckt in
	while (queue->Tail != queue->Head) 
	{
		MUI_Event event = queue->Buffer[queue->Tail];
		queue->Tail = (queue->Tail + 1) % EVENT_QUEUE_SIZE;

		printf("[MUI App] Mottog event av typ: %d vid koordinat (%d, %d)\n", event.Type, event.MouseX, event.MouseY);

		if (event.Type == MUIE_MOUSE_DOWN) 
		{
			// Hitta vilken widget som musen klickade på (Traversera objekt-trädet)
			// Låt oss simulera att vi hittade en specifik knapp i fönstret:
			MUI_Object clicked_widget = (MUI_Object)event.TargetWindow; // Exempelreferens

			if (clicked_widget && Widget_HitTest(clicked_widget, event.MouseX, event.MouseY)) 
			{
				
				// Distribuera eventet säkert till widgeten via vårt nya DoMethod!
				DoMethod(clicked_widget, struct MUIP_HandleEvent,
					.Base.MethodID = MUIM_HandleEvent,
					.Event = event
				);
			}
		}
	}
}

