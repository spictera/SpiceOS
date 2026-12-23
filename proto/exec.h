/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef _PROTO_EXEC_H
#define _PROTO_EXEC_H

#include <exec/ports.h>
#include <exec/types.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <exec/task_storage.h>
#include <exec/wait_word.h>
#include <exec/task_join.h>

#define SYSBASE GetSysBase()->ExecIface

#define AddTask(task, entry, stack, stack_sz, prio)         (SYSBASE->AddTask((task), (entry), (stack), (stack_sz), (prio)))
#define FindTask(name)                                      (SYSBASE->FindTask((name)))
#define CreateMsgPort()                                     (SYSBASE->CreateMsgPort())
#define DeleteMsgPort(port)                                 (SYSBASE->DeleteMsgPort((port)))
#define WaitPort(port)                                      (SYSBASE->WaitPort((port)))
#define PutMsg(port, msg)                                   (SYSBASE->PutMsg((port), (msg)))
#define GetMsg(port)                                        (SYSBASE->GetMsg((port)))
#define ReplyMsg(msg)                                       (SYSBASE->ReplyMsg((msg)))
#define CreateIORequest(port)                               (SYSBASE->CreateIORequest((port)))
#define DeleteIORequest(req)                                (SYSBASE->DeleteIORequest((req)))
#define OpenLibrary(name, ver)                              (SYSBASE->OpenLibrary((name), (ver)))
#define CloseLibrary(lib)                                   (SYSBASE->CloseLibrary((lib)))
#define RemLibrary(lib)                                     (SYSBASE->RemLibrary((lib)))
#define AddLibrary(lib)                                     (SYSBASE->AddLibrary((lib)))
#define ExecRemove(task)                                    (SYSBASE->Remove(task))
#define ExecEnqueue(list, task)                             (SYSBASE->Enqueue(list, task))
#define CurrentHart()                                       (SYSBASE->CurrentHart())
#define AddDevice(device)                                   (SYSBASE->AddDevice((device)))
#define DoIO(request)                                       (SYSBASE->DoIO((request)))
#define CurrentServicePort()                                (SYSBASE->CurrentServicePort())
#define GetMessageCredentials(message, user, group, app)    (SYSBASE->GetMessageCredentials((message), (user), (group), (app)))
#define OpenDevice(name, unit, req, flags)                  (SYSBASE->OpenDevice(name, unit, req, flags))
#define CloseDevice(request)                                (SYSBASE->CloseDevice((request)))
#define NewList(list)                                       (SYSBASE->NewList(list))

#define AddHead(list, node)                                 (SYSBASE->AddHead(list, node))
#define AddTail(list, node)                                 (SYSBASE->AddTail(list, node))
#define Enqueue(list, node)                                 (SYSBASE->Enqueue(list, node))
#define Insert(list, node, listNode)                        (SYSBASE->Insert(list, node, listNode))
#define NewList(list)                                       (SYSBASE->NewList(list))
#define RemHead(list)                                       (SYSBASE->RemHead(list))
#define Remove(node)                                        (SYSBASE->Remove(node))
#define RemTail(list)                                       (SYSBASE->RemTail(list))

#define AllocMem(bytes, flags)                              (SYSBASE->AllocMem((bytes), (flags)))
#define FreeMem(memory, bytes)                              (SYSBASE->FreeMem((memory), (bytes)))
#define AllocVec(bytes, flags)                              (SYSBASE->AllocVec((bytes), (flags)))
#define FreeVec(memory)                                     (SYSBASE->FreeVec((memory)))
#define AvailMem(flags)                                     (SYSBASE->AvailMem((flags)))
#define AllocAbs(bytes, location)                           (SYSBASE->AllocAbs((bytes), (location)))
#define CreateMemList(memory, bytes, attrs, priority, name) (SYSBASE->CreateMemList((memory),(bytes),(attrs),(priority),(name)))
#define AddMemList(list)                                    (SYSBASE->AddMemList((list)))
#define RemMemList(list)                                    (SYSBASE->RemMemList((list)))
#define AllocPooled(poolHeader, memSize)                    (SYSBASE->AllocPooled((poolHeader), (memSize)))
#define CreatePool(requirements,puddleSize,threshSize)      (SYSBASE->CreatePool((requirements), (puddleSize), (threshSize)))
#define DeletePool(poolHeader)                              (SYSBASE->DeletePool((poolHeader)))
#define FreePooled(poolHeader, memory, memSize)             (SYSBASE->FreePooled((poolHeader), (memory), (memSize)))

#define GetTaskStorage(key)                                 (SYSBASE->GetTaskStorage((key)))
#define SetTaskStorage(key,value,cleanup)                   (SYSBASE->SetTaskStorage((key),(value),(cleanup)))
#define ReleaseTaskStorage(key)                             (SYSBASE->ReleaseTaskStorage((key)))

#define WaitWord(word,expected)                             (SYSBASE->WaitWord((word),(expected)))
#define WakeWord(word,count)                                (SYSBASE->WakeWord((word),(count)))

#define CurrentTaskRuntimeTicks()                           (SYSBASE->CurrentTaskRuntimeTicks())
#define GetCurrentTask()                                    (SYSBASE->GetCurrentTask())
#define PrepareTaskJoin(task)                               (SYSBASE->PrepareTaskJoin(task))
#define CancelTaskJoin(task)                                (SYSBASE->CancelTaskJoin(task))
#define JoinTask(task)                                      (SYSBASE->JoinTask(task))
#define JoinTaskUntil(task,deadline)                        (SYSBASE->JoinTaskUntil((task),(deadline)))
#define DetachTask(task,stack,allocation)                   (SYSBASE->DetachTask((task),(stack),(allocation)))

#define WaitWordUntil(word,expected,deadline)               (SYSBASE->WaitWordUntil((word),(expected),(deadline)))
#define WaitWordInterruptible(word,expected,interrupt,deadline) (SYSBASE->WaitWordInterruptible((word),(expected),(interrupt),(deadline)))
#define JoinTaskInterruptible(task,interrupt,deadline)      (SYSBASE->JoinTaskInterruptible((task),(interrupt),(deadline)))

#endif

