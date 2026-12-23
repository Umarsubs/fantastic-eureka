#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include "client_mp.h"

#include <xanim/xanim.h>
#include <universal/assertive.h>
#include <qcommon/threads.h>
#include <qcommon/cmd.h>
#include <qcommon/mem_track.h>
#include <linux/sys_perf.h>
#include <qcommon/com_fileaccess.h>

#include <universal/com_memory.h>
#include <universal/q_parse.h>
#include <win32/win_local.h>
#include <win32/win_storage.h>
#include <gfx_d3d/r_rendercmds.h>
#include <physics/phys_local.h>
#include <devgui/devgui.h>
#include <client/client.h>
#include <qcommon/sv_msg_write_mp.h>
#include <cgame_mp/cg_local_mp.h>
#include <universal/com_files.h>
#include <ragdoll/ragdoll.h>
#include <DynEntity/DynEntity_client.h>
#include <database/database.h>
#include <sound/snd_public.h>
#include <stringed/stringed_hooks.h>
#include <gfx_d3d/r_init.h>
#include <qcommon/dl_main.h>
#include <server_mp/server_mp.h>
#include <universal/profile.h>
#include <qcommon/com_bsp.h>

#include <ui_mp/ui_mp.h>

#include "cl_auth.h"
#include "cl_connection_mp.h"
#include "cl_master.h"

#if !defined(__vita__)
#include <qcommon/run_plan.h>
#endif

// KISAK: the operating system's random generator, for the LAN scan token (as
// SV_NewChallengeValue in server_mp/sv_client_mp.cpp).
#include <ctime>
#if defined(_WIN32)
// RtlGenRandom; advapi32 is already linked by every Windows target.
extern "C" __declspec(dllimport) unsigned char __stdcall SystemFunction036(void *buffer, unsigned long length);
#elif defined(__linux__)
#include <sys/random.h>
#include <cerrno>
#elif defined(__APPLE__)
#include <stdlib.h>
#elif defined(__vita__)
#include <psp2/kernel/rng.h>
#endif

const dvar_t *cl_conXOffset;
const dvar_t *cl_hudDrawsBehindsUI;
const dvar_t *cl_showSend;
const dvar_t *input_invertPitch;
const dvar_t *cl_avidemo;
const dvar_t *cl_nodelta;
const dvar_t *cl_showServerCommands;
const dvar_t *motd;
const dvar_t *cl_connectTimeout;
const dvar_t *cl_sensitivity;
const dvar_t *cl_forceavidemo;
const dvar_t *cl_timeout;
const dvar_t *m_yaw;
const dvar_t *customclass[5];
const dvar_t *m_pitch;
const dvar_t *cl_activeAction;
const dvar_t *playlist;
const dvar_t *cl_debugMessageKey;
const dvar_t *systemlink;
const dvar_t *nextdemo;
const dvar_t *cl_connectionAttempts;
const dvar_t *onlinegame;
const dvar_t *cl_showMouseRate;
const dvar_t *m_forward;
const dvar_t *cl_packetdup;
const dvar_t *cl_mouseAccel;
const dvar_t *cl_maxpackets;
const dvar_t *cl_motdString;
const dvar_t *onlinegameandhost;
const dvar_t *cl_freezeDemo;
const dvar_t *cl_showTimeDelta;
const dvar_t *input_viewSensitivity;
const dvar_t *input_autoAim;
const dvar_t *cl_ingame;
const dvar_t *cl_inGameVideo;
const dvar_t *cl_noprint; 
const dvar_t *m_side;
const dvar_t *cl_profileTextY;
const dvar_t *cl_serverStatusResendTime;
const dvar_t *m_filter;
const dvar_t *cl_profileTextHeight;
const dvar_t *cl_shownuments;
const dvar_t *splitscreen;
const dvar_t *onlineunreankedgameandhost;
const dvar_t *cl_freelook;
const dvar_t *cl_shownet;

const dvar_t *cl_updateavailable;
const dvar_t *cl_updatefiles;
const dvar_t *cl_updateoldversion;
const dvar_t *cl_updateversion;
const dvar_t *cl_allowDownload;
const dvar_t *cl_wwwDownload;
const dvar_t *cl_talking;
const dvar_t *cl_hudDrawsBehindUI;
const dvar_t *cl_voice;
const dvar_t *name;
const dvar_t *xver;


serverStatus_s cl_serverStatusList[16];
int32_t serverStatusCount;

const char *customClassDvars[6] =
{
  "customclass1",
  "customclass2",
  "customclass3",
  "customclass4",
  "customclass5",
  NULL
};

BOOL g_waitingForServer;
BOOL cl_serverLoadingMap;

//ping_t *cl_pinglist;
ping_t cl_pinglist[16];

bool cl_waitingOnServerToLoadMap[STATIC_MAX_LOCAL_CLIENTS];

int32_t cl_maxLocalClients;
int32_t old_com_frameTime;
uint32_t frame_msec;

clientConnection_t clientConnections[STATIC_MAX_LOCAL_CLIENTS];
clientUIActive_t clientUIActives[STATIC_MAX_LOCAL_CLIENTS];
clientActive_t clients[STATIC_MAX_LOCAL_CLIENTS];

clientStatic_t cls;

int32_t lastUpdateKeyAuthTime;

char cl_cdkey[34] = {"                                "};

struct $03EB187DDD3425F4F7BCEA9E0EB47FBF // sizeof=0x2C
{                                       // ...
    char password[24];                  // ...
    netadr_t host;                      // ...
};
$03EB187DDD3425F4F7BCEA9E0EB47FBF rconGlob;

void TRACK_cl_main()
{
    track_static_alloc_internal(clients, sizeof(clientActive_t) * STATIC_MAX_LOCAL_CLIENTS /*1776604*/, "clients", 9);
    track_static_alloc_internal(clientConnections, sizeof(clientConnection_t) * STATIC_MAX_LOCAL_CLIENTS /*398824*/, "clientConnections", 9);
    track_static_alloc_internal(clientUIActives, sizeof(clientUIActive_t) * STATIC_MAX_LOCAL_CLIENTS, "clientUIActives", 9);
    track_static_alloc_internal(&cls, sizeof(clientStatic_t)/*3002480*/, "cls", 9);
}

int32_t autoupdateChecked;
void CL_GetAutoUpdate()
{
    if (autoupdateChecked)
    {
        if (strlen(cl_updatefiles->current.string))
            Sys_OpenURL(cl_updatefiles->current.string, 1);
    }
}

char CL_IsLocalClientActive(int32_t localClientNum)
{
    if (localClientNum)
        MyAssertHandler(
            ".\\client_mp\\cl_main_mp.cpp",
            350,
            0,
            "%s\n\t(localClientNum) = %i",
            "(localClientNum >= 0 && localClientNum < 1)",
            localClientNum);
    return 1;
}

int32_t CL_LocalActiveIndexFromClientNum(int32_t localClientNum)
{
    if (localClientNum)
        MyAssertHandler(
            ".\\client_mp\\cl_main_mp.cpp",
            498,
            0,
            "%s\n\t(localClientNum) = %i",
            "(localClientNum >= 0 && localClientNum < 1)",
            localClientNum);
    return 0;
}

int32_t CL_ControllerIndexFromClientNum(int32_t clientIndex)
{
    if (clientIndex)
        MyAssertHandler(
            ".\\client_mp\\cl_main_mp.cpp",
            506,
            0,
            "%s\n\t(clientIndex) = %i",
            "((clientIndex >= 0) && (clientIndex < 1))",
            clientIndex);
    return clientIndex;
}

char CL_AllLocalClientsDisconnected()
{
    int32_t client; // [esp+0h] [ebp-4h]

    if (!Sys_IsMainThread() && !Sys_IsRenderThread())
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 551, 0, "%s", "Sys_IsMainThread() || Sys_IsRenderThread()");
    if (!Sys_IsMainThread())
        return 1;
    if (UI_IsFullscreen(0))
        return 1;
    for (client = 0; client < 1; ++client)
    {
        if (clientUIActives[client].active && clientUIActives[client].connectionState >= CA_CONNECTING)
            return 0;
    }
    return 1;
}

char CL_AnyLocalClientChallenging()
{
    int32_t clientIndex; // [esp+0h] [ebp-4h]

    for (clientIndex = 0; clientIndex < 1; ++clientIndex)
    {
        if (clientUIActives[clientIndex].active && clientUIActives[clientIndex].connectionState == CA_CHALLENGING)
            return 1;
    }
    return 0;
}

const char *CL_GetUsernameForLocalClient()
{
    return name->current.string;
}

void CL_AddReliableCommand(int32_t localClientNum, const char *cmd)
{
    clientConnection_t *clc; // [esp+0h] [ebp-8h]

    clc = CL_GetLocalClientConnection(localClientNum);
    if (clc->reliableSequence - clc->reliableAcknowledge > 128)
        Com_Error(ERR_DROP, "EXE_ERR_CLIENT_CMD_OVERFLOW");
    MSG_WriteReliableCommandToBuffer(cmd, clc->reliableCommands[++clc->reliableSequence & 0x7F], 1024);
}

void CL_ShutdownDevGui()
{
    CL_DestroyDevGui();
    DevGui_Shutdown();
    Cmd_RemoveCommand("devgui_dvar");
    Cmd_RemoveCommand("devgui_cmd");
    Cmd_RemoveCommand("devgui_open");
}

void CL_ShutdownHunkUsers()
{
    int32_t client; // [esp+0h] [ebp-4h]

    Com_SyncThreads();
    if (cls.hunkUsersStarted)
    {
        for (client = 0; client < 1; ++client)
            CL_ShutdownCGame(client);
        Phys_Shutdown();
        if (cls.devGuiStarted)
        {
            CL_ShutdownDevGui();
            cls.devGuiStarted = 0;
        }
        CL_ShutdownUI();
        if (cls.uiStarted)
            MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 1330, 0, "%s", "!cls.uiStarted");
        cls.hunkUsersStarted = 0;
    }
}

void CL_ShutdownAll(bool destroyWindow)
{
    R_SyncRenderThread();
    CL_ShutdownHunkUsers();

    if (cls.rendererStarted)
    {
        CL_ShutdownRenderer(destroyWindow);
        iassert(!cls.rendererStarted);
    }

    track_shutdown(3);
}

char CL_AnyLocalClientsRunning()
{
    int32_t localClientNum; // [esp+0h] [ebp-4h]

    for (localClientNum = 0; localClientNum < 1; ++localClientNum)
    {
        if (clientUIActives[localClientNum].isRunning)
            return 1;
    }
    return 0;
}

void CL_MapLoading(const char *mapname)
{
    clientActive_t *LocalClientGlobals; // [esp+Ch] [ebp-10h]
    int32_t localClientNum; // [esp+10h] [ebp-Ch]
    int32_t localClientNuma; // [esp+10h] [ebp-Ch]
    int localClientNumb; // [esp+10h] [ebp-Ch]
    clientConnection_t *clc; // [esp+14h] [ebp-8h]
    clientConnection_t *clca; // [esp+14h] [ebp-8h]

    if (CL_AnyLocalClientsRunning())
    {
        g_waitingForServer = 0;
        for (localClientNum = 0; localClientNum < 1; ++localClientNum)
        {
            Con_Close(localClientNum);
            clientUIActives[localClientNum].keyCatchers = KEYCATCH_NONE;
            clientUIActives[localClientNum].displayHUDWithKeycatchUI = 0;
        }
        LiveStorage_UploadStats();
        UI_CloseAllMenus(0);
        cl_serverLoadingMap = 1;
#ifndef KISAK_NO_FASTFILES
        if (!com_sv_running->current.enabled)
            Cbuf_ExecuteBuffer(0, 0, "selectStringTableEntryInDvar mp/didyouknow.csv 0 didyouknow");
#endif
        if (clientUIActives[0].connectionState >= 5 && !I_stricmp(cls.servername, "localhost"))
        {
            memset((uint8_t *)cls.updateInfoString, 0, sizeof(cls.updateInfoString));
            for (localClientNuma = 0; localClientNuma < 1; ++localClientNuma)
            {
                if (CL_IsLocalClientActive(localClientNuma))
                {
                    LocalClientGlobals = CL_GetLocalClientGlobals(localClientNuma);
                    clc = CL_GetLocalClientConnection(localClientNuma);
                    clientUIActives[localClientNuma].connectionState = CA_CONNECTED;
                    memset((uint8_t *)clc->serverMessage, 0, sizeof(clc->serverMessage));
                    memset((uint8_t *)&LocalClientGlobals->gameState, 0, sizeof(LocalClientGlobals->gameState));
                    clc->lastPacketSentTime = -9999;
                    if (!*mapname)
                        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 1463, 0, "%s", "mapname[0]");
                    cl_waitingOnServerToLoadMap[localClientNuma] = 0;
                }
            }
        }
        else
        {
            Dvar_SetString((dvar_s *)nextmap, (char *)"");
            I_strncpyz(cls.servername, "localhost", 256);
            for (localClientNumb = NS_CLIENT1; localClientNumb < NS_SERVER; ++localClientNumb)
            {
                if (CL_IsLocalClientActive(localClientNumb))
                {
                    CL_Disconnect(localClientNumb);
                    KISAK_NULLSUB();
                    UI_CloseAll(localClientNumb);
                    clientUIActives[localClientNumb].connectionState = CA_CHALLENGING;
                    clca = CL_GetLocalClientConnection(localClientNumb);
                    clca->connectTime = -3000;
                    clca->qport = localClientNumb + g_qport;
                    NET_StringToAdr(cls.servername, &clca->serverAddress);
                    CL_CheckForResend(localClientNumb);
                    if (!*mapname)
                        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 1498, 0, "%s", "mapname[0]");
                    cl_waitingOnServerToLoadMap[localClientNumb] = 0;
                }
            }
        }
        SND_FadeAllSounds(0.0, 0);
    }
}

void CL_ResetSkeletonCache(int32_t localClientNum)
{
    clientActive_t *v1; // [esp+0h] [ebp-4h]

    if (!Sys_IsMainThread())
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 1512, 0, "%s", "Sys_IsMainThread()");
    if (!clients)
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 1513, 0, "%s", "clients");
    if (localClientNum)
        MyAssertHandler(
            ".\\client_mp\\cl_main_mp.cpp",
            1514,
            0,
            "localClientNum doesn't index MAX_LOCAL_CLIENTS\n\t%i not in [0, %i)",
            localClientNum,
            1);
    v1 = &clients[localClientNum];
    if (!++v1->skelTimeStamp)
        ++v1->skelTimeStamp;
    v1->skelMemoryStart = (char *)((uintptr_t)&v1->skelMemory[15] & ~(uintptr_t)15);
    v1->skelMemPos = 0;
}

void CL_ClearState(int32_t localClientNum)
{
    if (localClientNum < MAX_LOCAL_CLIENTS)
    {
        memset(CL_GetLocalClientGlobals(localClientNum), 0, sizeof(clientActive_t));
    }
    Com_ClientDObjClearAllSkel();
}

void CL_ClearStaticDownload()
{
    if (cls.wwwDlDisconnected)
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 1540, 0, "%s", "!cls.wwwDlDisconnected");
    cls.downloadRestart = 0;
    cls.downloadTempName[0] = 0;
    cls.downloadName[0] = 0;
    cls.originalDownloadName[0] = 0;
    cls.wwwDlInProgress = 0;
    cls.wwwDlDisconnected = 0;
    cls.downloadFlags = 0;
    DL_CancelDownload();
}

void CL_Cod4x_ResetConnection(clientConnection_t *clc)
{
    if (!clc)
        return;
    delete clc->cod4x;
    clc->cod4x = nullptr;
    clc->xprotoMode = 0;
    clc->xprotoLevel = 0;
}

namespace {
uint32_t CL_Cod4x_ReadLE32(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t CL_Cod4x_AdvanceClockMs(Cod4xConnState *state)
{
    const uint32_t now = static_cast<uint32_t>(cls.realtime);
    if (!state->hasLastRealtime)
    {
        state->lastRealtime = now;
        state->clockMs = now;
        state->hasLastRealtime = true;
        return state->clockMs;
    }
    const uint32_t delta = now - state->lastRealtime;
    state->lastRealtime = now;
    state->clockMs += static_cast<uint64_t>(delta);
    return state->clockMs;
}

bool CL_Cod4x_SendSinkCallback(void *user, const uint8_t *packet, size_t length)
{
    const int localClientNum = static_cast<int>(reinterpret_cast<intptr_t>(user));
    clientConnection_t *clc = CL_GetLocalClientConnection(localClientNum);
    return NET_SendPacket(static_cast<netsrc_t>(localClientNum), static_cast<int>(length), const_cast<uint8_t *>(packet), clc->serverAddress) != 0;
}

void CL_Cod4x_PumpReliable(int localClientNum)
{
    clientConnection_t *clc = CL_GetLocalClientConnection(localClientNum);
    if (!clc || clc->xprotoMode != 1 || !clc->cod4x || !clc->cod4x->reliableReady)
        return;

    Cod4xConnState *state = clc->cod4x;
    const uint64_t nowMs = CL_Cod4x_AdvanceClockMs(state);
    net_reliable::SendSink sink;
    sink.user = reinterpret_cast<void *>(static_cast<intptr_t>(localClientNum));
    sink.send = CL_Cod4x_SendSinkCallback;

    if (state->reliable.Pump(nowMs, 8, sink) != net_reliable::Status::Ok)
    {
        CL_Cod4x_ResetConnection(clc);
        Com_Error(ERR_DROP, "CoD4x reliable transport send failure");
    }
}

void CL_Cod4x_ProcessInbox(int localClientNum)
{
    clientConnection_t *clc = CL_GetLocalClientConnection(localClientNum);
    if (!clc || clc->xprotoMode != 1 || !clc->cod4x || !clc->cod4x->reliableReady)
        return;

    Cod4xConnState *state = clc->cod4x;
    uint32_t command = 0;
    std::vector<uint8_t> body;
    while (state->inbox.Next(&command, &body))
    {
        switch (xproto::ClassifyReliableCommand(command))
        {
        case xproto::JoinAction::ReplyStatsNone:
        {
            const std::vector<uint8_t> reply = xproto::BuildStatsNoneReply();
            if (reply.empty() || state->reliable.QueueMessage(reply.data(), reply.size()) != net_reliable::Status::Ok)
            {
                CL_Cod4x_ResetConnection(clc);
                Com_Error(ERR_DROP, "Failed to queue CoD4x stats reply");
                return;
            }
            CL_Cod4x_PumpReliable(localClientNum);
            break;
        }
        case xproto::JoinAction::FailAuthUnsupported:
        {
            CL_Cod4x_ResetConnection(clc);
            Com_Error(ERR_DROP, "This CoD4x server requires authentication; only sv_noauth 1 servers are supported by this client.");
            return;
        }
        case xproto::JoinAction::PassToProtocol21:
        {
            CL_ParseGamestateXProto(localClientNum, body.data(), body.size());
            if (!clc->cod4x || clc->xprotoMode != 1)
                return;
            break;
        }
        case xproto::JoinAction::Unknown:
        default:
            Com_DPrintf(CON_CHANNEL_CLIENT, "CoD4x: ignoring unknown reliable command %u (%u bytes)\n", command, static_cast<unsigned>(body.size()));
            break;
        }
    }
}
} // namespace

void CL_Disconnect(int32_t localClientNum)
{
    CL_ResetConnectionHandshake(localClientNum);
    int32_t v1; // eax
    connstate_t connstate; // [esp+4h] [ebp-Ch]
    clientConnection_t *clc; // [esp+8h] [ebp-8h]

    iassert(Sys_IsMainThread());
    
    clientUIActive_t *clUI = CL_GetLocalClientUIGlobals(localClientNum);

    if (clUI->isRunning)
    {
        connstate = CL_GetLocalClientConnectionState(localClientNum);
        if (connstate < CA_CONNECTED)
            clc = 0;
        else
            clc = CL_GetLocalClientConnection(localClientNum);
        if (connstate >= CA_CONNECTED && clc->demorecording)
        {
            v1 = CL_ControllerIndexFromClientNum(localClientNum);
            Cmd_ExecuteSingleCommand(localClientNum, v1, (char*)"stoprecord");
        }
        if (!cls.wwwDlDisconnected)
        {
            if (cls.download)
            {
                FS_FCloseFile(cls.download);
                cls.download = 0;
            }
            cls.downloadName[0] = 0;
            cls.downloadTempName[0] = 0;
            legacyHacks.cl_downloadName[0] = 0;
        }
        legacyHacks.cl_downloadName[0] = 0;
        if (connstate >= CA_CONNECTED && clc->demofile)
        {
            FS_FCloseFile(clc->demofile);
            clc->demofile = 0;
            clc->demoplaying = 0;
            clc->demorecording = 0;
        }
        SCR_StopCinematic(localClientNum);
        if (connstate >= CA_CONNECTED && clc->reliableSequence - clc->reliableAcknowledge <= 128)
        {
            CL_AddReliableCommand(localClientNum, "disconnect");
            CL_WritePacket(localClientNum);
            CL_WritePacket(localClientNum);
            CL_WritePacket(localClientNum);
        }
        CL_ClearState(localClientNum);
        Ragdoll_Shutdown();
        CL_ClearMutedList();
        if (connstate >= CA_CONNECTED)
        {
            CL_Cod4x_ResetConnection(clc);
            memset(clc, 0, sizeof(clientConnection_t));
        }
        clientUIActives[localClientNum].connectionState = CA_DISCONNECTED;
        if (!cls.wwwDlDisconnected)
            CL_ClearStaticDownload();
        DynEntCl_Shutdown(localClientNum);
        SND_DisconnectListener(localClientNum);
        if (connstate >= CA_CONNECTING)
            clUI->keyCatchers &= KEYCATCH_CONSOLE;
        KISAK_NULLSUB();
        // LWSS ADD
        CL_CancelPlatformAuthTicket();
        // LWSS END
        if (CL_AllLocalClientsDisconnected())
        {
            autoupdateStarted = 0;
            autoupdateFilename[0] = 0;
            Dvar_SetBool(sv_disableClientConsole, 0);
            cl_connectedToPureServer = 0;
            fs_checksumFeed = 0;
            LiveStorage_UploadStats();
        }
    }
}

void CL_ForwardCommandToServer(int32_t localClientNum, const char *string)
{
    const char *cmd = Cmd_Argv(0);
    if (*cmd != '-')
    {
        if (CL_GetLocalClientConnectionState(localClientNum) < CA_CONNECTED || *cmd == '+' || CL_GetLocalClientConnection(localClientNum)->demoplaying)
        {
            Com_Printf(CON_CHANNEL_CLIENT, "Unknown command \"%s\"\n", cmd);
        }
        else if (Cmd_Argc() <= 1)
        {
            CL_AddReliableCommand(localClientNum, cmd);
        }
        else
        {
            CL_AddReliableCommand(localClientNum, string);
        }
    }
}

void CL_RequestAuthorization(int localClientNum)
{
    //__int16 v1; // ax
    //const char *v2; // eax
    //int32_t j; // [esp+10h] [ebp-78h]
    //int32_t l; // [esp+14h] [ebp-74h]
    //char md5Str[36]{ 0 }; // [esp+18h] [ebp-70h] BYREF
    //const dvar_s *v6; // [esp+3Ch] [ebp-4Ch]
    //char nums[64]; // [esp+40h] [ebp-48h] BYREF
    //int32_t i; // [esp+84h] [ebp-4h]
    //
    //lastUpdateKeyAuthTime = cls.realtime;
    // KISAKKEY
    //if (!CL_CDKeyValidate(cl_cdkey, cl_cdkeychecksum))
    //{
    //    Com_Error(ERR_DROP, "EXE_ERR_INVALID_CD_KEY");
    //    return;
    //}
    //if (!cls.authorizeServer.port)
    //{
    //    Com_Printf(CON_CHANNEL_CLIENT, "Resolving %s\n", com_authServerName->current.string);
    //    if (!NET_StringToAdr((char *)com_authServerName->current.string, &cls.authorizeServer))
    //    {
    //        Com_Printf(CON_CHANNEL_CLIENT, "Couldn't resolve address\n");
    //        return;
    //    }
    //    cls.authorizeServer.port = BigShort(com_authPort->current.integer);
    //    v1 = BigShort(cls.authorizeServer.port);
    //    Com_Printf(
    //        14,
    //        "%s resolved to %i.%i.%i.%i:%i\n",
    //        com_authServerName->current.string,
    //        cls.authorizeServer.ip[0],
    //        cls.authorizeServer.ip[1],
    //        cls.authorizeServer.ip[2],
    //        cls.authorizeServer.ip[3],
    //        v1);
    //}
    //if (cls.authorizeServer.type != NA_BAD)
    //{
    //    if (Dvar_GetBool("fs_restrict"))
    //    {
    //        I_strncpyz(nums, "demo", 64);
    //    }
    //    else
    //    {
    //        j = 0;
    //        l = strlen(cl_cdkey);
    //        if (l > 32)
    //            l = 32;
    //        for (i = 0; i < l; ++i)
    //        {
    //            if (cl_cdkey[i] >= 48 && cl_cdkey[i] <= 57
    //                || cl_cdkey[i] >= 97 && cl_cdkey[i] <= 122
    //                || cl_cdkey[i] >= 65 && cl_cdkey[i] <= 90)
    //            {
    //                nums[j++] = cl_cdkey[i];
    //            }
    //        }
    //        nums[j] = 0;
    //    }
    //    v6 = Dvar_RegisterBool("cl_anonymous", 0, 0x1Bu, "Allow anonymous log in");
    //    //CL_BuildMd5StrFromCDKey(md5Str);
    //    v2 = va("getKeyAuthorize %i %s PB %s", v6->current.color[0], nums, md5Str);
    //    NET_OutOfBandPrint(localClientNum, cls.authorizeServer, v2);
    //}
}

void CL_ForwardToServer_f()
{
    char command[1028]; // [esp+Ch] [ebp-408h] BYREF

    if (CL_GetLocalClientConnection(0)->demoplaying || CL_GetLocalClientConnectionState(0) != CA_ACTIVE)
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "Not connected to a server.\n");
    }
    else if (Cmd_Argc() > 1)
    {
        Cmd_ArgsBuffer(1, command, 1024);
        CL_AddReliableCommand(0, command);
    }
}

void CL_Setenv_f()
{
    char *v0; // eax
    char *v1; // eax
    const char *v2; // eax
    const char *v3; // eax
    const char *v4; // eax
    char *env; // [esp+0h] [ebp-414h]
    char buffer[1028]; // [esp+4h] [ebp-410h] BYREF
    int32_t i; // [esp+40Ch] [ebp-8h]
    int32_t argc; // [esp+410h] [ebp-4h]

    argc = Cmd_Argc();
    if (argc <= 2)
    {
        if (argc == 2)
        {
            v2 = Cmd_Argv(1);
            env = getenv(v2);
            if (env)
            {
                v3 = Cmd_Argv(1);
                Com_Printf(CON_CHANNEL_DONT_FILTER, "%s=%s\n", v3, env);
            }
            else
            {
                v4 = Cmd_Argv(1);
                Com_Printf(CON_CHANNEL_DONT_FILTER, "%s undefined\n", v4);
            }
        }
    }
    else
    {
        v0 = (char *)Cmd_Argv(1);
        I_strncpyz(buffer, v0, 1024);
        I_strncat(buffer, 1024, "=");
        for (i = 2; i < argc; ++i)
        {
            v1 = (char *)Cmd_Argv(i);
            I_strncat(buffer, 1024, v1);
            I_strncat(buffer, 1024, " ");
        }
#ifdef _WIN32
        _putenv(buffer);
#else
        // POSIX putenv retains its argument; buffer is stack storage. Preserve
        // the Windows copy semantics and NAME= removal behavior explicitly.
        char *value = strchr(buffer, '=');
        if (value)
        {
            *value++ = '\0';
            if (*value)
                setenv(buffer, value, 1);
            else
                unsetenv(buffer);
        }
#endif
    }
}

void CL_DisconnectLocalClient(int32_t localClientNum)
{
    bool disconnected; // [esp+0h] [ebp-Ch]

    SCR_StopCinematic(localClientNum);
    disconnected = CL_GetLocalClientConnectionState(localClientNum) > CA_LOGO;
    CL_Disconnect(localClientNum);
    if (disconnected)
    {
        if (CL_AllLocalClientsDisconnected())
            Com_Error(ERR_DISCONNECT, "PLATFORM_DISCONNECTED_FROM_SERVER");
    }
}

void CL_Reconnect_f()
{
    if (strlen(cls.servername) && strcmp(cls.servername, "localhost"))
    {
        Cbuf_AddText(0, va("connect %s reconnect\n", cls.servername));
    }
    else
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "Can't reconnect to localhost.\n");
    }
}

void CL_ResetPureClientAtServer(int32_t localClientNum)
{
    const char *v1; // eax

    v1 = va("vdr");
    CL_AddReliableCommand(localClientNum, v1);
}

void CL_SendPureChecksums(int32_t localClientNum)
{
    char *pChecksums; // [esp+0h] [ebp-40Ch]
    char cMsg[1028]; // [esp+4h] [ebp-408h] BYREF

    pChecksums = FS_ReferencedIwdPureChecksums();
    Com_sprintf(cMsg, 0x400u, "Va ");
    I_strncat(cMsg, 1024, pChecksums);
    cMsg[0] += 13;
    cMsg[1] += 15;
    CL_AddReliableCommand(localClientNum, cMsg);
}

void CL_Vid_Restart_f()
{
    uint8_t *v0; // eax
    const char *v1; // eax
    BOOL v2; // [esp+0h] [ebp-D4h]
    const char *info; // [esp+4h] [ebp-D0h]
    XZoneInfo zoneInfo[1]; // [esp+8h] [ebp-CCh] BYREF
    char zoneName[64]; // [esp+14h] [ebp-C0h] BYREF
    char mapname[64]; // [esp+54h] [ebp-80h] BYREF
    clientActive_t *LocalClientGlobals; // [esp+98h] [ebp-3Ch]
    clientUIActive_t *clientUIActive; // [esp+9Ch] [ebp-38h]
    connstate_t connstate; // [esp+A0h] [ebp-34h]
    int32_t localClientNum; // [esp+A4h] [ebp-30h]
    clientConnection_t *clc; // [esp+A8h] [ebp-2Ch]
    int32_t clientStateBytes; // [esp+ACh] [ebp-28h]
    MemoryFile memFile; // [esp+B0h] [ebp-24h] BYREF
    uint8_t *clientStateBuf; // [esp+CCh] [ebp-8h]
    int32_t fileSystemRestarted; // [esp+D0h] [ebp-4h]

    if (com_sv_running->current.enabled)
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "Listen server cannot video restart.\n");
    }
    else
    {
        localClientNum = 0;
        LocalClientGlobals = CL_GetLocalClientGlobals(0);
        clientUIActive = clientUIActives;
        clc = CL_GetLocalClientConnection(0);
        connstate = CL_GetLocalClientConnectionState(0);
        clientStateBuf = 0;
        clientStateBytes = 0;
        if (clientUIActives[0].cgameInitialized)
        {
            v0 = (uint8_t *)Z_VirtualAlloc(0xA00000, "demo", 0);
            MemFile_InitForWriting(&memFile, 0xA00000, v0, 1, 0);
            CL_ArchiveClientState(localClientNum, &memFile);
            MemFile_StartSegment(&memFile, -1);
            clientStateBytes = memFile.bytesUsed;
            clientStateBuf = (uint8_t *)Z_VirtualAlloc(memFile.bytesUsed, "CL_Vid_Restart_f", 10);
            memcpy(clientStateBuf, memFile.buffer, clientStateBytes);
            Z_VirtualFree(memFile.buffer);
        }
        com_expectedHunkUsage = 0;
        g_waitingForServer = 0;
        SND_StopSounds(SND_KEEP_REVERB);
        CL_ShutdownHunkUsers();
        CL_ShutdownRef();
        cls.rendererStarted = 0;
        CL_ResetPureClientAtServer(localClientNum);
        Com_Restart();
        Dvar_RegisterInt("loc_language", 0, (DvarLimits)0xE00000000LL, DVAR_ARCHIVE | DVAR_LATCH, "The current language locale");
        Dvar_RegisterBool("loc_translate", true, DVAR_LATCH, "Turn on string translation");
        Dvar_RegisterBool("fs_ignoreLocalized", false, DVAR_LATCH | DVAR_CHEAT, "Ignore localized assets");
        v2 = FS_ConditionalRestart(localClientNum, clc->checksumFeed) || cls.gameDirChanged;
        fileSystemRestarted = v2;
        SEH_UpdateLanguageInfo();
        Dvar_SetInt(cl_paused, 0);
        CL_InitRef();
        CL_InitRenderer();
        CL_StartHunkUsers();
        if (connstate > CA_CONNECTED)
        {
            info = CL_GetConfigString(localClientNum, CS_SERVERINFO);
            v1 = Info_ValueForKey(info, "mapname");
            I_strncpyz(mapname, v1, 64);
            DB_ResetZoneSize(0);
            Com_sprintf(zoneName, 0x40u, "%s_load", mapname);
            zoneInfo[0].name = zoneName;
            zoneInfo[0].allocFlags = DB_ZONE_LOAD;
            zoneInfo[0].freeFlags = DB_ZONE_LOAD | DB_ZONE_DEV;
            DB_LoadXAssets(zoneInfo, 1u, 0);
            DB_SyncXAssets();
            DB_UpdateDebugZone();
            CL_InitCGame(localClientNum);
            CL_SendPureChecksums(localClientNum);
        }
        if (fileSystemRestarted && !com_dedicated->current.integer)
            LiveStorage_ReadStats();
        if (clientStateBuf)
        {
            if (clientUIActive->cgameInitialized)
            {
                MemFile_InitForReading(&memFile, clientStateBytes, clientStateBuf, 0);
                CL_ArchiveClientState(localClientNum, &memFile);
                MemFile_MoveToSegment(&memFile, -1);
            }
            Z_VirtualFree(clientStateBuf);
        }
    }
}

void CL_Snd_Restart_f()
{
    uint8_t *v0; // eax
    uint8_t *soundStateBuf; // [esp+0h] [ebp-90h]
    MemoryFile memFile; // [esp+4h] [ebp-8Ch] BYREF
    snd_listener listeners[2]; // [esp+20h] [ebp-70h] BYREF

    if (com_sv_running->current.enabled)
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "Listen server cannot sound restart.\n");
    }
    else
    {
        Hunk_CheckTempMemoryClear();
        v0 = (uint8_t *)Z_VirtualAlloc(0xA00000, "demo", 0);
        MemFile_InitForWriting(&memFile, 0xA00000, v0, 1, 0);
        SND_Save(&memFile);
        MemFile_StartSegment(&memFile, -1);
        soundStateBuf = (uint8_t *)Z_VirtualAlloc(memFile.bytesUsed, "CL_Snd_Restart_f", 10);
        memcpy(soundStateBuf, memFile.buffer, memFile.bytesUsed);
        Z_VirtualFree(memFile.buffer);
        SND_SaveListeners(listeners);
        SND_Shutdown();
        SND_InitDriver();
        SND_Init();
        SND_RestoreListeners(listeners);
        CL_Vid_Restart_f();
        MemFile_InitForReading(&memFile, memFile.bytesUsed, soundStateBuf, 0);
        SND_Restore(&memFile);
        MemFile_MoveToSegment(&memFile, -1);
        Z_VirtualFree(soundStateBuf);
    }
}

void CL_Configstrings_f()
{
    clientActive_t *LocalClientGlobals; // [esp+0h] [ebp-10h]
    int32_t ofs; // [esp+4h] [ebp-Ch]
    int32_t i; // [esp+Ch] [ebp-4h]

    if (clientUIActives[0].connectionState == 9)
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(0);
        for (i = 0; i < 2442; ++i)
        {
            ofs = LocalClientGlobals->gameState.stringOffsets[i];
            if (ofs)
                Com_Printf(CON_CHANNEL_DONT_FILTER, "%4i: %s\n", i, &LocalClientGlobals->gameState.stringData[ofs]);
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "Not connected to a server.\n");
    }
}

void CL_Clientinfo_f()
{
    char *v0; // eax

    Com_Printf(CON_CHANNEL_DONT_FILTER, "--------- Client Information ---------\n");
    Com_Printf(CON_CHANNEL_DONT_FILTER, "state: %i\n", clientUIActives[0].connectionState);
    Com_Printf(CON_CHANNEL_DONT_FILTER, "Server: %s\n", cls.servername);
    Com_Printf(CON_CHANNEL_DONT_FILTER, "User info settings:\n");
    v0 = Dvar_InfoString(0, 2);
    Info_Print(v0);
    Com_Printf(CON_CHANNEL_DONT_FILTER, "--------------------------------------\n");
}

bool CL_WasMapAlreadyLoaded()
{
    return com_sv_running->current.enabled;
}

void LoadMapLoadscreen(const char *mapname)
{
    XZoneInfo zoneInfo[1]; // [esp+0h] [ebp-54h] BYREF
    char zoneName[68]; // [esp+Ch] [ebp-48h] BYREF

    DB_ResetZoneSize(0);
    Com_sprintf(zoneName, 0x40u, "%s_load", mapname);
    zoneInfo[0].name = zoneName;
    zoneInfo[0].allocFlags = DB_ZONE_LOAD;
    zoneInfo[0].freeFlags = DB_ZONE_LOAD | DB_ZONE_DEV;
    DB_LoadXAssets(zoneInfo, 1u, 0);
    DB_SyncXAssets();
    DB_UpdateDebugZone();
}

void CL_DownloadsComplete(int32_t localClientNum)
{
    char *v1; // eax
    const char *v2; // eax
    const char *v3; // eax
    const char *info; // [esp+10h] [ebp-98h]
    char *fn; // [esp+14h] [ebp-94h]
    char gametype[68]; // [esp+18h] [ebp-90h] BYREF
    clientConnection_t *clc; // [esp+5Ch] [ebp-4Ch]
    char mapname[68]; // [esp+60h] [ebp-48h] BYREF

    clc = CL_GetLocalClientConnection(localClientNum);
    if (autoupdateStarted)
    {
        if (autoupdateFilename)
        {
            if (strlen(autoupdateFilename) > 4)
            {
                v1 = FS_ShiftStr("ni]Zm^l", 7);
                fn = va("%s/%s", v1, autoupdateFilename);
                Sys_QuitAndStartProcess(fn, 0);
            }
        }
        autoupdateStarted = 0;
        CL_Disconnect(localClientNum);
        return;
    }
    if (cls.downloadRestart)
    {
        if (com_sv_running->current.enabled)
            MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 2571, 0, "%s", "!com_sv_running->current.enabled");
        cls.downloadRestart = 0;
        FS_Restart(localClientNum, clc->checksumFeed);
        CL_Vid_Restart_f();
        if (!cls.wwwDlDisconnected)
            CL_AddReliableCommand(localClientNum, "donedl");
        cls.wwwDlDisconnected = 0;
        CL_ClearStaticDownload();
        return;
    }
    Com_SyncThreads();
    if (cls.wwwDlDisconnected)
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 2604, 0, "%s", "!cls.wwwDlDisconnected");
    clientUIActives[localClientNum].connectionState = CA_LOADING;
    Com_Printf(CON_CHANNEL_CLIENT, "Setting state to CA_LOADING in CL_DownloadsComplete\n");
    if (!CL_WasMapAlreadyLoaded())
    {
        info = CL_GetConfigString(localClientNum, CS_SERVERINFO);
        v2 = Info_ValueForKey(info, "mapname");
        I_strncpyz(mapname, v2, 64);
        v3 = Info_ValueForKey(info, "g_gametype");
        I_strncpyz(gametype, v3, 64);
        if (cls.gameDirChanged)
            CL_Vid_Restart_f();
        if (!g_waitingForServer)
            LoadMapLoadscreen(mapname);
        UI_SetMap(mapname, gametype);
        SCR_UpdateScreen();
        CL_ShutdownAll(false);
        Com_Restart();
        if (cls.hunkUsersStarted)
            MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 2640, 0, "%s", "!cls.hunkUsersStarted");
        CL_InitRenderer();
        CL_StartHunkUsers();
        SCR_UpdateScreen();
    LABEL_25:
        Dvar_SetInt(cl_paused, 1);
        CL_InitCGame(localClientNum);
        CL_SendPureChecksums(localClientNum);
        CL_WritePacket(localClientNum);
        CL_WritePacket(localClientNum);
        CL_WritePacket(localClientNum);
        return;
    }
    if (!cls.hunkUsersStarted)
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 2649, 0, "%s", "cls.hunkUsersStarted");
    if (!CL_IsCgameInitialized(localClientNum))
        goto LABEL_25;
}

void CL_DisconnectError(char *message)
{
    char *v1; // eax
    char *v2; // eax
    char *v3; // [esp-4h] [ebp-4h]

    if (!message)
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 3157, 0, "%s", "message");
    v3 = SEH_SafeTranslateString(message);
    v1 = SEH_SafeTranslateString((char*)"EXE_SERVERDISCONNECTREASON");
    v2 = UI_ReplaceConversionString(v1, v3);
    Com_Error(ERR_SERVERDISCONNECT, "%s", v2);
}

void CL_UpdateInfoPacket(netadr_t from)
{
    __int16 v1; // ax
    __int16 v2; // ax
    const char *v3; // eax
    int32_t v4; // eax
    char *v5; // eax
    char *v6; // eax

    if (cls.autoupdateServer.type == NA_BAD)
    {
        Com_DPrintf(CON_CHANNEL_CLIENT, "CL_UpdateInfoPacket:  Auto-Updater has bad address\n");
    }
    else
    {
        v1 = BigShort(cls.autoupdateServer.port);
        Com_DPrintf(
            CON_CHANNEL_CLIENT,
            "Auto-Updater resolved to %i.%i.%i.%i:%i\n",
            cls.autoupdateServer.ip[0],
            cls.autoupdateServer.ip[1],
            cls.autoupdateServer.ip[2],
            cls.autoupdateServer.ip[3],
            v1);
        if (NET_CompareAdr(from, cls.autoupdateServer))
        {
            v3 = Cmd_Argv(1);
            v4 = atoi(v3);
            Dvar_SetBool(cl_updateavailable, v4 != 0);
            if (cl_updateavailable->current.enabled)
            {
                v5 = (char *)Cmd_Argv(2);
                Dvar_SetString((dvar_s *)cl_updatefiles, v5);
                v6 = (char *)Cmd_Argv(3);
                Dvar_SetString((dvar_s *)cl_updateversion, v6);
                Dvar_SetString((dvar_s *)cl_updateoldversion, (char*)"1.0");
            }
        }
        else
        {
            v2 = BigShort(from.port);
            Com_DPrintf(
                CON_CHANNEL_CLIENT,
                "CL_UpdateInfoPacket:  Received packet from %i.%i.%i.%i:%i\n",
                from.ip[0],
                from.ip[1],
                from.ip[2],
                from.ip[3],
                v2);
        }
    }
}

void CL_InitServerInfo(serverInfo_t *server, netadr_t adr)
{
    server->adr = adr;
    server->clients = 0;
    server->hostName[0] = 0;
    server->mapName[0] = 0;
    server->maxClients = 0;
    server->maxPing = 0;
    server->minPing = 0;
    server->ping = -1;
    server->game[0] = 0;
    server->gameType[0] = 0;
    server->netType = 0;
    server->allowAnonymous = 0;
    server->dirty = 1;
    server->requestCount = 0;
}

int32_t CL_FindServerInfo(netadr_t adr)
{
    int32_t cmp; // [esp+0h] [ebp-14h]
    int32_t low; // [esp+4h] [ebp-10h]
    int32_t i; // [esp+8h] [ebp-Ch]
    int32_t ia; // [esp+8h] [ebp-Ch]
    int32_t high; // [esp+Ch] [ebp-8h]

    low = 0;
    high = cls.numglobalservers;
    while (1)
    {
        while (1)
        {
            if (low >= high)
                return 0;
            i = (high + low) / 2;
            cmp = NET_CompareAdrSigned(&adr, &cls.globalServers[i].adr);
            if (cmp >= 0)
                break;
            high = (high + low) / 2;
        }
        if (cmp <= 0)
            break;
        low = i + 1;
    }
    do
        --i;
    while (i >= 0 && !NET_CompareAdrSigned(&adr, &cls.globalServers[i].adr));
    ia = i + 1;
    do
        CL_InitServerInfo(&cls.globalServers[ia++], adr);
    while (ia < cls.numglobalservers && !NET_CompareAdrSigned(&adr, &cls.globalServers[ia].adr));
    return 1;
}

int32_t CL_CompareAdrSigned(netadr_t *a, netadr_t *b)
{
    return NET_CompareAdrSigned(a, b);
}

void CL_SortGlobalServers()
{
    qsort(
        cls.globalServers,
        cls.numglobalservers,
        sizeof(cls.globalServers[0]),
        (int(*)(const void *, const void *))CL_CompareAdrSigned);
}

MasterQuery cl_masterQuery;
LanScan cl_lanScan;

// Starts the scan whose replies CL_ServerInfoPacket will list; see
// qcommon/master_server.h.  Returns the token to send as the getinfo challenge.
static const char *CL_NewLanScanToken()
{
    uint8_t random[LAN_SCAN_TOKEN_BYTES] = {};
    bool filled = false;
#if defined(_WIN32)
    filled = SystemFunction036(random, sizeof(random)) != 0;
#elif defined(__linux__)
    ssize_t generated;
    do
        generated = getrandom(random, sizeof(random), 0);
    while (generated < 0 && errno == EINTR);
    filled = generated == static_cast<ssize_t>(sizeof(random));
#elif defined(__APPLE__)
    arc4random_buf(random, sizeof(random));
    filled = true;
#elif defined(__vita__)
    filled = sceKernelGetRandomNumber(random, sizeof(random)) >= 0;
#endif
    if (!filled)
    {
        // Guessable, but still a value an outsider has to guess for each scan.
        uint32_t mixed = static_cast<uint32_t>(time(nullptr)) * 2654435761u ^ Sys_Milliseconds();
        for (uint8_t &byte : random)
        {
            mixed = mixed * 1664525u + 1013904223u + static_cast<uint32_t>(rand());
            byte = static_cast<uint8_t>(mixed >> 24);
        }
    }
    Master_LanScanAsked(&cl_lanScan, random, Sys_Milliseconds());
    return cl_lanScan.token;
}

// Refuses a new master address while a remote server is in control of the
// client.  Game servers set client dvars by name (systeminfo, codinfo,
// setClientDvar); none of those may decide who the client asks for its server
// list.  A listen server's own client is not restricted.
static bool CL_MasterDvarChangeAllowed(dvar_s *dvar, DvarValue value)
{
    (void)value;
    if (clientUIActives[0].connectionState < CA_CONNECTING)
        return true;
    if (com_sv_running && com_sv_running->current.enabled)
        return true;
    Com_Printf(
        CON_CHANNEL_CLIENT,
        "%s cannot be changed while connected to a server\n",
        dvar && dvar->name ? dvar->name : "The master server");
    return false;
}

void CL_ProtectMasterDvars()
{
    // Installing the check validates the current value with it, so install it
    // only once: a second call while connected would reset the setting.
    for (const dvar_t *dvar : { com_masterServerName, com_masterPort })
    {
        if (dvar && dvar->domainFunc != CL_MasterDvarChangeAllowed)
            Dvar_SetDomainFunc((dvar_s *)dvar, CL_MasterDvarChangeAllowed);
    }
}

void CL_ServersResponsePacket(netadr_t from, msg_t *msg)
{
    MasterServerEntry addresses[MASTER_MAX_ENTRIES_PER_PACKET];
    int32_t numservers;
    int32_t skipped;
    int32_t i;
    serverInfo_t *server;
    int32_t count;
    netadr_t adr;

    // Only the master this client asked may answer, and only soon after it was
    // asked.  Retail took a list from anyone.
    if (from.type != NA_IP || !Master_QueryAccepts(&cl_masterQuery, from.ip, from.port, Sys_Milliseconds()))
    {
        Com_DPrintf(
            CON_CHANNEL_CLIENT,
            "Ignoring a server list from %s: it is not the master server that was asked\n",
            NET_AdrToString(from));
        return;
    }

    Com_Printf(CON_CHANNEL_CLIENT, "CL_ServersResponsePacket\n");
    cls.waitglobalserverresponse = 0;
    numservers = Master_ParseServersResponse(msg->data, msg->cursize, addresses, MASTER_MAX_ENTRIES_PER_PACKET, &skipped);
    if (skipped)
        Com_DPrintf(CON_CHANNEL_CLIENT, "%d unusable addresses in the server list were skipped\n", skipped);
    count = cls.numglobalservers;
    for (i = 0; i < numservers && count < 20000; ++i)
    {
        Com_DPrintf(
            CON_CHANNEL_CLIENT,
            "server: %d ip: %d.%d.%d.%d:%d\n",
            i,
            addresses[i].ip[0],
            addresses[i].ip[1],
            addresses[i].ip[2],
            addresses[i].ip[3],
            (addresses[i].portHigh << 8) | addresses[i].portLow);
        memset(&adr, 0, sizeof(adr));
        adr.type = NA_IP;
        adr.ip[0] = addresses[i].ip[0];
        adr.ip[1] = addresses[i].ip[1];
        adr.ip[2] = addresses[i].ip[2];
        adr.ip[3] = addresses[i].ip[3];
        adr.port = BigShort((int16_t)((addresses[i].portHigh << 8) | addresses[i].portLow));
        if (!CL_FindServerInfo(adr))
        {
            server = &cls.globalServers[count++];
            CL_InitServerInfo(server, adr);
        }
    }
    cls.numglobalservers = count;
    CL_SortGlobalServers();
    Com_Printf(CON_CHANNEL_CLIENT, "%d servers parsed (total %d)\n", numservers, count);
}

void CL_InitLoad(const char *mapname, const char *gametype)
{
    if (CL_AnyLocalClientsRunning())
    {
        com_expectedHunkUsage = 0;
        UI_SetMap((char*)mapname, (char*)gametype);
        clientUIActives[0].connectionState = (connstate_t)(clientUIActives[0].connectionState < 5 ? 0 : 5);
        SCR_UpdateScreen();
    }
}

void CL_WriteDemoClientArchive(
    const clientConnection_t *clc,
    const clientActive_t *cl,
    int32_t localClientNum,
    int32_t index)
{
    char *archive; // [esp+0h] [ebp-8h]
    uint8_t msgType; // [esp+7h] [ebp-1h] BYREF

    archive = (char *)&cl->clientArchive[index];
    msgType = 1;
    FS_Write((char *)&msgType, 1u, clc->demofile);
    FS_Write((char *)&index, 4u, clc->demofile);
    FS_Write(archive + 4, 0xCu, clc->demofile);
    FS_Write(archive + 16, 0xCu, clc->demofile);
    FS_Write(archive + 32, 4u, clc->demofile);
    FS_Write(archive + 28, 4u, clc->demofile);
    FS_Write(archive, 4u, clc->demofile);
    FS_Write(archive + 36, 0xCu, clc->demofile);
}

void CL_WriteNewDemoClientArchive(int32_t localClientNum)
{
    clientActive_t *LocalClientGlobals; // [esp+0h] [ebp-8h]
    clientConnection_t *clc; // [esp+4h] [ebp-4h]

    clc = CL_GetLocalClientConnection(localClientNum);
    LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
    while (clc->lastClientArchiveIndex != LocalClientGlobals->clientArchiveIndex)
    {
        CL_WriteDemoClientArchive(clc, LocalClientGlobals, localClientNum, clc->lastClientArchiveIndex);
        clc->lastClientArchiveIndex = (clc->lastClientArchiveIndex + 1) % 256;
    }
}

void CL_WriteDemoMessage(int32_t localClientNum, msg_t *msg, int32_t headerBytes)
{
    clientConnection_t *LocalClientConnection; // eax
    uint32_t len; // [esp+0h] [ebp-10h]
    clientConnection_t *clc; // [esp+4h] [ebp-Ch]
    int32_t swlen; // [esp+8h] [ebp-8h] BYREF
    uint8_t networkPacketMarker; // [esp+Fh] [ebp-1h] BYREF

    LocalClientConnection = CL_GetLocalClientConnection(0);
    networkPacketMarker = 0;
    FS_Write((char *)&networkPacketMarker, 1u, LocalClientConnection->demofile);
    clc = CL_GetLocalClientConnection(localClientNum);
    swlen = clc->serverMessageSequence;
    FS_Write((char *)&swlen, 4u, clc->demofile);
    swlen = msg->cursize - headerBytes;
    len = swlen;
    FS_Write((char *)&swlen, 4u, clc->demofile);
    FS_Write((char *)&msg->data[headerBytes], len, clc->demofile);
}

char CL_PacketEvent(int localClientNum, netadr_t from, msg_t *msg, int32_t time)
{
    connstate_t connstate; // [esp+4h] [ebp-18h]
    int32_t savedServerMessageSequence; // [esp+8h] [ebp-14h]
    clientConnection_t *clc; // [esp+Ch] [ebp-10h]
    int32_t headerBytes; // [esp+10h] [ebp-Ch]
    int32_t savedReliableAcknowledge; // [esp+14h] [ebp-8h]

    if (msg->cursize >= 4 && *(uint32_t *)msg->data == -1)
        return CL_ConnectionlessPacket(localClientNum, from, msg, time);

    connstate = CL_GetLocalClientConnectionState(localClientNum);
    if (connstate >= CA_CONNECTED)
    {
        clc = CL_GetLocalClientConnection(localClientNum);
        if (msg->cursize >= 4)
        {
            if (NET_CompareAdr(from, clc->netchan.remoteAddress))
            {
                clc->lastPacketTime = cls.realtime;
                if (clc->xprotoMode == 1 && clc->cod4x && clc->cod4x->reliableReady &&
                    msg->cursize >= 20 && CL_Cod4x_ReadLE32(msg->data) == net_reliable::kMagic)
                {
                    Cod4xConnState *state = clc->cod4x;
                    const uint64_t nowMs = CL_Cod4x_AdvanceClockMs(state);
                    net_reliable::ReceiveInfo info;
                    if (state->reliable.Receive(msg->data, static_cast<size_t>(msg->cursize), nowMs, &info) == net_reliable::Status::Ok)
                    {
                        uint8_t drainBuf[2048];
                        for (;;)
                        {
                            const size_t n = state->reliable.Drain(drainBuf, sizeof(drainBuf));
                            if (n == 0)
                                break;
                            if (!state->inbox.Append(drainBuf, n))
                            {
                                CL_Cod4x_ResetConnection(clc);
                                Com_Error(ERR_DROP, "CoD4x reliable command stream framing error");
                                return 0;
                            }
                        }
                        CL_Cod4x_ProcessInbox(localClientNum);
                        CL_Cod4x_PumpReliable(localClientNum);
                    }
                    return 1;
                }
                if (Netchan_Process(&clc->netchan, msg))
                {
                    headerBytes = msg->readcount;
                    savedServerMessageSequence = clc->serverMessageSequence;
                    savedReliableAcknowledge = clc->reliableAcknowledge;
                    clc->serverMessageSequence = *(uint32_t *)msg->data;
                    clc->reliableAcknowledge = MSG_ReadLong(msg);
                    if (clc->reliableAcknowledge >= clc->reliableSequence - 128)
                    {
                        CL_Netchan_Decode(&msg->data[msg->readcount], msg->cursize - msg->readcount);
                        CL_ParseServerMessage(localClientNum, msg);
                        if (msg->overflowed)
                        {
                            Com_DPrintf(CON_CHANNEL_CLIENT, "ignoring illegible message");
                            clc->serverMessageSequence = savedServerMessageSequence;
                            clc->reliableAcknowledge = savedReliableAcknowledge;
                            return 0;
                        }
                        else
                        {
                            if (clc->demorecording)
                            {
                                if (!clc->demowaiting)
                                {
                                    CL_WriteNewDemoClientArchive(localClientNum);
                                    CL_WriteDemoMessage(localClientNum, msg, headerBytes);
                                }
                            }
                            return 1;
                        }
                    }
                    else
                    {
                        clc->reliableAcknowledge = clc->reliableSequence;
                        return 0;
                    }
                }
                else
                {
                    return 0;
                }
            }
            else
            {
                Com_DPrintf(CON_CHANNEL_CLIENT, "%s:sequenced packet without connection\n", NET_AdrToString(from));
                return 0;
            }
        }
        else
        {
            Com_Printf(CON_CHANNEL_CLIENT, "%s: Runt packet\n", NET_AdrToString(from));
            return 1;
        }
    }
    else
    {
        Com_DPrintf(CON_CHANNEL_CLIENT, "%s: Got msg sequence %i but connstate (%i) is < CA_CONNECTED\n", NET_AdrToString(from), *(uint32_t *)msg->data, connstate);
        return 0;
    }
}

void CL_VoiceTransmit(int32_t localClientNum)
{
    if (localClientNum)
        MyAssertHandler(
            "c:\\trees\\cod3\\src\\client_mp\\client_mp.h",
            1072,
            0,
            "localClientNum doesn't index 1\n\t%i not in [0, %i)",
            localClientNum,
            1);
    if ((int)(Sys_Milliseconds() - cl_voiceCommunication.voicePacketLastTransmit) >= 200
        || cl_voiceCommunication.voicePacketCount >= 10)
    {
        if (cl_voiceCommunication.voicePacketCount > 0)
        {
            CL_WriteVoicePacket(localClientNum);
            cl_voiceCommunication.voicePacketCount = 0;
        }
        cl_voiceCommunication.voicePacketLastTransmit = Sys_Milliseconds();
    }
}

void CL_RunOncePerClientFrame(int32_t localClientNum, int32_t msec)
{
    int32_t v2; // eax

    FakeLag_Frame();
    if (UI_IsFullscreen(localClientNum))
        CL_SyncGpu(0);
    IN_Frame();
    if (cl_avidemo->current.integer && msec)
    {
        if (clientUIActives[0].connectionState == 9 || cl_forceavidemo->current.enabled)
        {
            v2 = CL_ControllerIndexFromClientNum(localClientNum);
            Cmd_ExecuteSingleCommand(0, v2, (char*)"screenshot silent\n");
        }
        msec = (int)(1000.0 / (double)cl_avidemo->current.integer * com_timescaleValue);
        if (!msec)
            msec = 1;
    }
    cls.realFrametime = msec;
    cls.frametime = msec;
    cls.realtime += msec;
    frame_msec = com_frameTime - old_com_frameTime;
    if (com_frameTime == old_com_frameTime)
        frame_msec = 1;
    if (frame_msec > 0xC8)
        frame_msec = 200;
    old_com_frameTime = com_frameTime;
}

void CL_FinishMotdDownload()
{
    void *buf; // [esp+0h] [ebp-8h] BYREF
    int32_t fileSize; // [esp+4h] [ebp-4h]

    fileSize = FS_ReadFile("motd.txt", &buf);
    if (fileSize >= 0)
    {
        Dvar_SetStringByName("motd", (const char*)buf);
        FS_FreeFile((char*)buf);
    }
}

void CL_BeginDownload(char *localName, char *remoteName);

void CL_NextDownload(int32_t localClientNum);

static bool CL_CommitWWWDownload(const char *temporary, const char *destination)
{
#ifdef _WIN32
    // Both names are under fs_homepath. Replace atomically and report failure;
    // FS_CopyFile has no return value and can silently fail to open the target.
    return MoveFileExA(temporary, destination, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    return rename(temporary, destination) == 0;
#endif
}

void CL_WWWDownload()
{
    dlStatus_t ret = (dlStatus_t)DL_DownloadLoop();
    if (ret == DL_CONTINUE)
        return;

    if (DL_DLIsMotd())
    {
        if (ret == DL_DONE)
            CL_FinishMotdDownload();
        cls.wwwDlInProgress = 0;
        return;
    }

    if (ret == DL_DONE)
    {
        char to_ospath[260];
        FS_BuildOSPath((char*)fs_homepath->current.string, cls.originalDownloadName, (char*)"", to_ospath);
        to_ospath[strlen(to_ospath) - 1] = 0;
        if (!CL_CommitWWWDownload(cls.downloadTempName, to_ospath))
        {
            remove(cls.downloadTempName);
            ret = DL_FAILED;
        }
    }

    if (ret == DL_DONE)
    {
        cls.download = 0;
        cls.downloadName[0] = 0;
        cls.downloadTempName[0] = 0;
        I_strncpyz(legacyHacks.cl_downloadName, "", sizeof(legacyHacks.cl_downloadName));
        if (cls.wwwDlDisconnected)
        {
            if (!autoupdateStarted)
                Cbuf_AddText(0, "reconnect\n");
        }
        else
        {
            CL_AddReliableCommand(0, "wwwdl done");
        }
        cls.wwwDlInProgress = 0;
        CL_NextDownload(0);
    }
    else if (cls.wwwDlDisconnected)
    {
        cls.wwwDlDisconnected = 0;
        CL_ClearStaticDownload();
        Com_Error(ERR_DROP, "HTTP download failed");
    }
    else
    {
        Com_Printf(CON_CHANNEL_CLIENT, "HTTP download failed; falling back to server download\n");
        CL_AddReliableCommand(0, "wwwdl fail");
        cls.wwwDlInProgress = 0;
        I_strncpyz(cls.downloadName, cls.originalDownloadName, sizeof(cls.downloadName));
        Com_sprintf(cls.downloadTempName, sizeof(cls.downloadTempName), "%s.tmp", cls.originalDownloadName);
        legacyHacks.cl_downloadCount = 0;
    }
}

void CL_CheckForUpdateKeyAuth(int localClientNum)
{
    if (CL_GetLocalClientConnectionState(localClientNum) == CA_ACTIVE)
    {
        clientConnection_t *clc = CL_GetLocalClientConnection(localClientNum);
        if (cls.realtime - lastUpdateKeyAuthTime > 300000)
        {
            if (net_lanauthorize->current.enabled || !Sys_IsLANAddress(clc->serverAddress))
                CL_RequestAuthorization(localClientNum);
        }
    }
}

#if !defined(__vita__)
#include <client/cl_run_plan.h>
#endif

void CL_Frame(int localClientNum)
{
    clientUIActive_t *clUI = CL_GetLocalClientUIGlobals(localClientNum);
    connstate_t connstate = CL_GetLocalClientConnectionState(localClientNum);
    Hunk_CheckTempMemoryClear();
    Hunk_CheckTempMemoryHighClear();
#if !defined(__vita__)
    if (localClientNum == 0)
        kisak::client_run::Frame(
            cls.uiStarted && CL_GetLocalClientConnectionState(0) == CA_DISCONNECTED && UI_IsFullscreen(0),
            CL_GetLocalClientConnectionState(0) == CA_ACTIVE);
#endif
    if (clUI->isRunning)
    {
        CL_DevGuiFrame(localClientNum);
        {
            PROF_SCOPED("CL_VoiceFrame");
            CL_VoiceFrame(localClientNum);
        }
        CL_UpdateColor(localClientNum);
        CL_CheckUserinfo(localClientNum);
        CL_CheckForResend(localClientNum);
        CL_Cod4x_PumpReliable(localClientNum);
        CL_CheckTimeout(localClientNum);


        if (DL_InProgress())
            CL_WWWDownload();

        CL_UpdateInGameState(localClientNum);
        CL_SetCGameTime(localClientNum);
        CL_CreateCmdsDuringConnection(localClientNum);
        if (connstate < CA_ACTIVE && connstate >= CA_CONNECTED)
            CL_SendCmd(localClientNum);
        CL_CheckForUpdateKeyAuth(localClientNum);
    }
}

void CL_CheckUserinfo(int32_t localClientNum)
{
    if (CL_GetLocalClientConnectionState(localClientNum) >= CA_CHALLENGING && !cl_paused->current.integer && (dvar_modifiedFlags & 2) != 0)
    {
        CL_AddReliableCommand(localClientNum, va("userinfo \"%s\"", Dvar_InfoString(localClientNum, 2)));
    }
}

void CL_UpdateInGameState(int32_t localClientNum)
{
    if (CL_GetLocalClientConnectionState(localClientNum) == CA_ACTIVE)
    {
        if (!cl_ingame->current.enabled)
            Dvar_SetBool((dvar_s *)cl_ingame, 1);
    }
    else if (cl_ingame->current.enabled)
    {
        Dvar_SetBool((dvar_s *)cl_ingame, 0);
    }
}

void CL_VoiceFrame(int32_t localClientNum)
{
    if (localClientNum)
        MyAssertHandler(
            "c:\\trees\\cod3\\src\\client_mp\\client_mp.h",
            1072,
            0,
            "localClientNum doesn't index 1\n\t%i not in [0, %i)",
            localClientNum,
            1);
    Voice_GetLocalVoiceData();
    Voice_Playback();
}

bool CL_IsLocalClientInGame(int32_t localClientNum)
{
    return CL_GetLocalClientConnectionState(localClientNum) == CA_ACTIVE;
}

bool CL_IsClientLocal(int32_t clientNum)
{
    for (int client = 0; client < STATIC_MAX_LOCAL_CLIENTS; ++client)
    {
        if (CL_GetLocalClientConnectionState(client) > CA_LOADING && CG_GetClientNum(client) == clientNum)
            return true;
    }
    return false;
}

void CL_ParseBadPacket_f()
{
    msg_t msg; // [esp+0h] [ebp-30h] BYREF
    int32_t fileSize; // [esp+28h] [ebp-8h]
    char *file; // [esp+2Ch] [ebp-4h] BYREF

    fileSize = FS_ReadFile("badpacket.dat", (void **)&file);
    if (fileSize >= 0)
    {
        msg.overflowed = 0;
        msg.readOnly = 0;
        msg.splitData = 0;
        msg.maxsize = 0;
        memset(&msg.splitSize, 0, 16);
        msg.cursize = fileSize;
        msg.data = (uint8_t *)file;
        MSG_ReadLong(&msg);
        MSG_ReadLong(&msg);
        if (!alwaysfails)
            MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 4257, 1, "Time to debug this packet, baby!");
        CL_ParseServerMessage(NS_CLIENT1, &msg);
        FS_FreeFile(file);
    }
}

void CL_ShutdownRef()
{
    R_SyncRenderThread();
    CL_ShutdownRenderer(1);
    track_shutdown(3);
    StatMon_Reset();
}

void CL_InitRenderer()
{
    int32_t localClientNum; // [esp+0h] [ebp-4h]

    if (cls.rendererStarted)
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 4284, 0, "%s", "!cls.rendererStarted");
    cls.rendererStarted = 1;
    R_BeginRegistration(&cls.vidConfig);
    ScrPlace_SetupUnsafeViewport(&scrPlaceFullUnsafe, 0, 0, cls.vidConfig.displayWidth, cls.vidConfig.displayHeight);
    ScrPlace_SetupViewport(&scrPlaceFull, 0, 0, cls.vidConfig.displayWidth, cls.vidConfig.displayHeight);
    for (localClientNum = 0; localClientNum < 1; ++localClientNum)
        ScrPlace_SetupViewport(&scrPlaceView[localClientNum], 0, 0, cls.vidConfig.displayWidth, cls.vidConfig.displayHeight);
    cls.whiteMaterial = Material_RegisterHandle("white", IMAGE_TRACK_UI);
    cls.consoleMaterial = Material_RegisterHandle("console", IMAGE_TRACK_UI);
    cls.consoleFont = R_RegisterFont("fonts/consoleFont", IMAGE_TRACK_UI);
    g_console_field_width = cls.vidConfig.displayWidth - 48;
    g_consoleField.widthInPixels = cls.vidConfig.displayWidth - 48;
    g_consoleField.charHeight = g_console_char_height;
    g_consoleField.fixedSize = 1;
    StatMon_Reset();
    Con_InitClientAssets();
}

void CL_ShutdownRenderer(int32_t destroyWindow)
{
    iassert(cls.rendererStarted || destroyWindow);
    cls.rendererStarted = 0;
    Com_ShutdownWorld();
    if (IsFastFileLoad() && destroyWindow)
        CM_Shutdown();
    R_Shutdown(destroyWindow);
    cls.whiteMaterial = 0;
    cls.consoleMaterial = 0;
    cls.consoleFont = 0;
    //Con_ShutdownClientAssets(); (NULLSUB)
}

void CL_StartHunkUsers()
{
    if (cls.hunkUsersStarted)
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 4400, 0, "%s", "!cls.hunkUsersStarted");
    if (CL_AnyLocalClientsRunning())
    {
        if (!cls.soundStarted)
            MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 4405, 0, "%s", "cls.soundStarted");
        if (!cls.rendererStarted)
            MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 4406, 0, "%s", "cls.rendererStarted");
        if (!cls.uiStarted)
        {
            CL_InitUI();
            if (!cls.uiStarted)
                MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 4411, 0, "%s", "cls.uiStarted");
        }
        if (!cls.devGuiStarted)
        {
            cls.devGuiStarted = 1;
            CL_InitDevGui();
        }
        cls.hunkUsersStarted = 1;
    }
}

cmd_function_s CL_DevGuiDvar_f_VAR;
cmd_function_s CL_DevGuiCmd_f_VAR;
cmd_function_s CL_DevGuiOpen_f_VAR;

void CL_InitDevGui()
{
    DevGui_Init();
    Cmd_AddCommandInternal("devgui_dvar", CL_DevGuiDvar_f, &CL_DevGuiDvar_f_VAR);
    Cmd_AddCommandInternal("devgui_cmd", CL_DevGuiCmd_f, &CL_DevGuiCmd_f_VAR);
    Cmd_AddCommandInternal("devgui_open", CL_DevGuiOpen_f, &CL_DevGuiOpen_f_VAR);
    CL_CreateDevGui();
}

void CL_DevGuiDvar_f()
{
    const char *v0; // eax
    const char *v1; // eax
    const char *v2; // eax
    const char *v3; // eax
    const dvar_s *dvar; // [esp+0h] [ebp-4h]

    if (Cmd_Argc() == 3)
    {
        v1 = Cmd_Argv(2);
        dvar = Dvar_FindVar(v1);
        if (dvar)
        {
            v3 = Cmd_Argv(1);
            DevGui_AddDvar(v3, dvar);
        }
        else
        {
            v2 = Cmd_Argv(2);
            Com_Printf(CON_CHANNEL_DEVGUI, "dvar '%s' doesn't exist\n", v2);
        }
    }
    else
    {
        v0 = Cmd_Argv(0);
        Com_Printf(CON_CHANNEL_DONT_FILTER, "USAGE: %s \"devgui path\" dvarName\n", v0);
    }
}

void CL_DevGuiCmd_f()
{
    const char *v0; // eax
    const char *v1; // eax
    char *v2; // [esp-4h] [ebp-4h]

    if (Cmd_Argc() == 3)
    {
        v2 = (char *)Cmd_Argv(2);
        v1 = Cmd_Argv(1);
        DevGui_AddCommand(v1, v2);
    }
    else
    {
        v0 = Cmd_Argv(0);
        Com_Printf(CON_CHANNEL_DONT_FILTER, "USAGE: %s \"devgui path\" \"command text\"\n", v0);
    }
}

void CL_DevGuiOpen_f()
{
    const char *v0; // eax
    const char *v1; // eax

    if (Cmd_Argc() == 2)
    {
        v1 = Cmd_Argv(1);
        DevGui_OpenMenu(v1);
    }
    else
    {
        v0 = Cmd_Argv(0);
        Com_Printf(CON_CHANNEL_DONT_FILTER, "USAGE: %s \"devgui path\"\n", v0);
    }
}

int32_t CL_ScaledMilliseconds()
{
    return cls.realtime;
}

static void CL_SetFastFileNames(GfxConfiguration *config, bool dedicatedServer)
{
    iassert(config);

    config->codeFastFileName = "code_post_gfx_mp";
    config->uiFastFileName = !dedicatedServer ? "ui_mp" : 0;
    config->commonFastFileName = "common_mp";
    config->localizedCodeFastFileName = "localized_code_post_gfx_mp";
    config->localizedCommonFastFileName = "localized_common_mp";
    config->modFastFileName = DB_ModFileExists() != 0 ? "mod" : NULL;
}



static void SetupGfxConfig(GfxConfiguration *config)
{
    iassert(config);

    config->maxClientViews = 1;
    config->entCount = MAX_GENTITIES;
    config->entnumNone = ENTITYNUM_NONE;
    config->entnumOrdinaryEnd = ENTITYNUM_WORLD;
    config->threadContextCount = THREAD_CONTEXT_COUNT;
    config->critSectCount = CRITSECT_COUNT;
}

void CL_InitRef()
{
    GfxConfiguration config; // [esp+0h] [ebp-30h] BYREF

    Com_Printf(CON_CHANNEL_CLIENT, "----- Initializing Renderer ----\n");
    SetupGfxConfig(&config);
    CL_SetFastFileNames(&config, 0);
    R_ConfigureRenderer(&config);
    Dvar_SetInt(cl_paused, 0);
}

void CL_startSingleplayer_f()
{
    if (!Sys_IsMainThread())
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 4558, 0, "%s", "Sys_IsMainThread()");
    // Retail started cod3sp.exe; this port's singleplayer program has its own
    // name (win_local.h).
    Sys_QuitAndStartProcess(KISAK_SP_PROGRAM, 0);
}

void CL_DrawLogo(int32_t localClientNum)
{
    float fade; // [esp+44h] [ebp-24h]
    int32_t time; // [esp+48h] [ebp-20h]
    float h1; // [esp+4Ch] [ebp-1Ch]
    float h0; // [esp+50h] [ebp-18h]
    float color[4]; // [esp+54h] [ebp-14h] BYREF
    float w; // [esp+64h] [ebp-4h]

    iassert(CL_GetLocalClientConnectionState(localClientNum) == CA_LOGO);
    
    time = cls.realtime - cls.logo.startTime;
    if (cls.realtime - cls.logo.startTime >= cls.logo.fadein)
    {
        if (time <= cls.logo.duration - cls.logo.fadeout)
            fade = 1.0;
        else
            fade = (double)(cls.logo.duration - time) / (double)cls.logo.fadeout;
    }
    else
    {
        fade = (double)time / (double)cls.logo.fadein;
    }
    if (fade >= 0.0)
    {
        if (fade > 1.0)
            fade = 1.0;
    }
    else
    {
        fade = 0.0;
    }
    color[0] = fade;
    color[1] = fade;
    color[2] = fade;
    color[3] = 1.0;
    w = (float)cls.vidConfig.displayWidth;
    h0 = ((double)cls.vidConfig.displayHeight + (double)cls.vidConfig.displayHeight) / 3.0;
    h1 = (double)cls.vidConfig.displayHeight - h0;
    R_AddCmdDrawStretchPic(0.0, 0.0, w, h0, 0.0, 0.0, 1.0, 1.0, color, cls.logo.material[0]);
    R_AddCmdDrawStretchPic(0.0, h0, w, h1, 0.0, 0.0, 1.0, 1.0, color, cls.logo.material[1]);
    if (time > cls.logo.duration)
        CL_StopLogo(localClientNum);
}

void CL_StopLogo(int32_t localClientNum)
{
    clientUIActives[localClientNum].connectionState = CA_DISCONNECTED;
}

void CL_PlayLogo_f()
{
    const char *v0; // eax
    const char *v1; // eax
    const char *v2; // eax
    char *v3; // eax
    char *v4; // eax
    float v5; // [esp+8h] [ebp-48h]
    float v6; // [esp+Ch] [ebp-44h]
    float v7; // [esp+10h] [ebp-40h]
    const char *name; // [esp+4Ch] [ebp-4h]

    if (Cmd_Argc() != 5)
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "USAGE: logo <image name> <fadein seconds> <full duration seconds> <fadeout seconds>\n");
        return;
    }
    Com_DPrintf(CON_CHANNEL_DONT_FILTER, "CL_PlayLogo_f\n");
    if (clientUIActives[0].connectionState == CA_CINEMATIC)
    {
        SCR_StopCinematic(0);
    }
    else if (clientUIActives[0].connectionState == CA_LOGO)
    {
        CL_StopLogo(0);
    }
    else if (clientUIActives[0].connectionState)
    {
        return;
    }
    clientUIActives[0].connectionState = CA_LOGO;
    if (cls.uiStarted)
        UI_SetActiveMenu(0, UIMENU_NONE);
    SND_StopSounds(SND_STOP_ALL);
    SND_FadeAllSounds(1.0, 0);
    name = Cmd_Argv(1);
    v0 = Cmd_Argv(2);
    v7 = atof(v0);
    cls.logo.fadein = (int)(v7 * 1000.0f);
    v1 = Cmd_Argv(3);
    v6 = atof(v1);
    cls.logo.duration = (int)(v6 * 1000.0f);
    v2 = Cmd_Argv(4);
    v5 = atof(v2);
    cls.logo.fadeout = (int)(v5 * 1000.0f);
    cls.logo.duration += cls.logo.fadeout + cls.logo.fadein;
    v3 = va("%s1", name);
    cls.logo.material[0] = Material_RegisterHandle(v3, IMAGE_TRACK_UI);
    v4 = va("%s2", name);
    cls.logo.material[1] = Material_RegisterHandle(v4, IMAGE_TRACK_UI);
    cls.logo.startTime = cls.realtime + 100;
}

void CL_StopLogoOrCinematic(int32_t localClientNum)
{
    connstate_t clcState = CL_GetLocalClientConnectionState(localClientNum);
    if (clientUIActives[0].connectionState == CA_CINEMATIC)
    {
        SCR_StopCinematic(localClientNum);
    }
    else
    {
        iassert(clcState == CA_LOGO);
        CL_StopLogo(localClientNum);
    }
    SND_StopSounds(SND_STOP_ALL);
    if (clcState)
        UI_SetActiveMenu(localClientNum, UIMENU_NONE);
    else
        UI_SetActiveMenu(localClientNum, UIMENU_MAIN);
}

void CL_ToggleMenu_f()
{
    uiMenuCommand_t ActiveMenu; // [esp+0h] [ebp-18h]
    connstate_t connstate; // [esp+8h] [ebp-10h]
    clientConnection_t *clc; // [esp+10h] [ebp-8h]

    clc = CL_GetLocalClientConnection(0);
    connstate = clientUIActives[0].connectionState;
    if ((clientUIActives[0].keyCatchers & KEYCATCH_UI) != 0)
        ActiveMenu = UI_GetActiveMenu(0);
    else
        ActiveMenu = UIMENU_NONE;
    if (clc->demoplaying)
    {
    LABEL_13:
        UI_SetActiveMenu(0, UIMENU_MAIN);
        return;
    }
    if (connstate != CA_ACTIVE)
    {
        if (!cl_waitingOnServerToLoadMap[0])
            return;
        goto LABEL_13;
    }
    if ((clientUIActives[0].keyCatchers & KEYCATCH_UI) != 0 && ActiveMenu == UIMENU_INGAME)
    {
        UI_SetActiveMenu(0, UIMENU_NONE);
    }
    else if (!clientUIActives[0].keyCatchers)
    {
        UI_SetActiveMenu(0, UIMENU_INGAME);
    }
}

void CL_WriteAllDemoClientArchive(int32_t localClientNum)
{
    const clientActive_t *LocalClientGlobals; // [esp+0h] [ebp-Ch]
    clientConnection_t *clc; // [esp+4h] [ebp-8h]
    int32_t index; // [esp+8h] [ebp-4h]

    clc = CL_GetLocalClientConnection(localClientNum);
    LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
    for (index = 0; index < 256; ++index)
        CL_WriteDemoClientArchive(clc, LocalClientGlobals, localClientNum, index);
}

cmd_function_s CL_ForwardToServer_f_VAR;
cmd_function_s CL_Configstrings_f_VAR;
cmd_function_s CL_Clientinfo_f_VAR;
cmd_function_s CL_Vid_Restart_f_VAR;
cmd_function_s CL_Vid_Restart_f_VAR_SERVER;
cmd_function_s CL_Snd_Restart_f_VAR;
cmd_function_s CL_Snd_Restart_f_VAR_SERVER;
cmd_function_s CL_Disconnect_f_VAR;
cmd_function_s CL_Disconnect_f_VAR_SERVER;
cmd_function_s CL_Record_f_VAR;
cmd_function_s CL_StopRecord_f_VAR;
cmd_function_s CL_PlayDemo_f_VAR_0;
cmd_function_s CL_PlayDemo_f_VAR_SERVER_0;
cmd_function_s CL_PlayDemo_f_VAR;
cmd_function_s CL_PlayDemo_f_VAR_SERVER;
cmd_function_s CL_PlayCinematic_f_VAR;
cmd_function_s CL_PlayUnskippableCinematic_f_VAR;
cmd_function_s CL_PlayLogo_f_VAR;
cmd_function_s CL_Connect_f_VAR;
cmd_function_s CL_Connect_f_VAR_SERVER;
cmd_function_s CL_Reconnect_f_VAR;
cmd_function_s CL_Reconnect_f_VAR_SERVER;
cmd_function_s CL_LocalServers_f_VAR;
cmd_function_s CL_GlobalServers_f_VAR;
cmd_function_s CL_Rcon_f_VAR;
cmd_function_s CL_Ping_f_VAR;
cmd_function_s CL_Ping_f_VAR_SERVER;
cmd_function_s CL_ServerStatus_f_VAR;
cmd_function_s CL_ServerStatus_f_VAR_SERVER;
cmd_function_s CL_Setenv_f_VAR;
cmd_function_s CL_ShowIP_f_VAR;
cmd_function_s CL_ToggleMenu_f_VAR;
cmd_function_s CL_OpenedIWDList_f_VAR;
cmd_function_s CL_ReferencedIWDList_f_VAR;
cmd_function_s CL_UpdateLevelHunkUsage_VAR;
cmd_function_s CL_startSingleplayer_f_VAR;
cmd_function_s CL_ParseBadPacket_f_VAR;
cmd_function_s CL_CubemapShot_f_VAR;
cmd_function_s CL_OpenScriptMenu_f_VAR;
cmd_function_s UI_OpenMenu_f_VAR;
cmd_function_s UI_CloseMenu_f_VAR;
cmd_function_s UI_ListMenus_f_VAR;
cmd_function_s UI_ListMenuItems_f_VAR;
cmd_function_s Com_WriteLocalizedSoundAliasFiles_VAR;
cmd_function_s CL_SelectStringTableEntryInDvar_f_VAR;
cmd_function_s KISAK_NULLSUB_VAR;

void CL_Record_f()
{
    int32_t v0; // eax
    int32_t number; // [esp+4h] [ebp-2C8h]
    clientActive_t *LocalClientGlobals; // [esp+8h] [ebp-2C4h]
    __int16 configStringCount; // [esp+Ch] [ebp-2C0h]
    int32_t compressedSize; // [esp+18h] [ebp-2B4h]
    connstate_t connstate; // [esp+1Ch] [ebp-2B0h]
    uint8_t (*bufData)[131072]; // [esp+20h] [ebp-2ACh]
    char demoName[64]; // [esp+24h] [ebp-2A8h] BYREF
    uint8_t (*compressedBuf)[131072]; // [esp+15Ch] [ebp-170h]
    int32_t localClientNum; // [esp+160h] [ebp-16Ch]
    msg_t buf; // [esp+164h] [ebp-168h] BYREF
    SnapshotInfo_s snapInfo; // [esp+18Ch] [ebp-140h] BYREF
    char name[260]; // [esp+1A4h] [ebp-128h] BYREF
    int32_t len; // [esp+2ACh] [ebp-20h] BYREF
    clientConnection_t *clc; // [esp+2B0h] [ebp-1Ch]
    uint8_t type; // [esp+2BFh] [ebp-Dh] BYREF
    const entityState_s *ent; // [esp+2C0h] [ebp-Ch]
    const char *s; // [esp+2C4h] [ebp-8h]
    int32_t i; // [esp+2C8h] [ebp-4h]

    LargeLocal bufData_large_local(0x20000); // [esp+2B4h] [ebp-18h] BYREF
    LargeLocal compressedBuf_large_local(0x20000); // [esp+10h] [ebp-2BCh] BYREF

    //LargeLocal::LargeLocal(&bufData_large_local, 0x20000);
    //bufData = (uint8_t (*)[131072])LargeLocal::GetBuf(&bufData_large_local);
    bufData = (uint8_t (*)[131072])bufData_large_local.GetBuf();
    //LargeLocal::LargeLocal(&compressedBuf_large_local, 0x20000);
    //compressedBuf = (uint8_t (*)[131072])LargeLocal::GetBuf(&compressedBuf_large_local);
    compressedBuf = (uint8_t (*)[131072])compressedBuf_large_local.GetBuf();
    if (Cmd_Argc() <= 2)
    {
        localClientNum = 0;
        clc = CL_GetLocalClientConnection(0);
        connstate = CL_GetLocalClientConnectionState(localClientNum);
        if (clc->demorecording)
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "Already recording.\n");
        }
        else if (connstate == CA_ACTIVE)
        {
            if (Cmd_Argc() == 2)
            {
                s = Cmd_Argv(1);
                I_strncpyz(demoName, (char *)s, 64);
                Com_sprintf(name, 0x100u, "demos/%s.dm_%d", demoName, 1);
            }
            else
            {
                for (number = 0; number <= 9999; ++number)
                {
                    Com_sprintf(demoName, 0x40u, "demo%04i", number);
                    Com_sprintf(name, 0x100u, "demos/%s.dm_%d", demoName, 1);
                    if (!FS_FileExists(name))
                        break;
                }
            }
            Com_Printf(CON_CHANNEL_DONT_FILTER, "recording to %s.\n", name);
            v0 = FS_FOpenFileWrite(name);
            clc->demofile = v0;
            if (clc->demofile)
            {
                clc->demorecording = 1;
                I_strncpyz(clc->demoName, demoName, 64);
                clc->demowaiting = 1;
                MSG_Init(&buf, (uint8_t *)bufData, 0x20000);
                MSG_WriteLong(&buf, clc->reliableSequence);
                MSG_WriteByte(&buf, 1u);
                MSG_WriteLong(&buf, clc->serverCommandSequence);
                LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
                MSG_WriteByte(&buf, 2u);
                configStringCount = 0;
                for (i = 0; i < 2442; ++i)
                {
                    if (LocalClientGlobals->gameState.stringOffsets[i])
                        ++configStringCount;
                }
                MSG_WriteShort(&buf, configStringCount);
                for (i = 0; i < 2442; ++i)
                {
                    if (LocalClientGlobals->gameState.stringOffsets[i])
                    {
                        s = &LocalClientGlobals->gameState.stringData[LocalClientGlobals->gameState.stringOffsets[i]];
                        MSG_WriteBit0(&buf);
                        MSG_WriteBits(&buf, i, 0xCu);
                        MSG_WriteBigString(&buf, (char *)s);
                    }
                }
                svsHeaderValid = 1;
                svsHeader.mapCenter[0] = cls.mapCenter[0];
                svsHeader.mapCenter[1] = cls.mapCenter[1];
                svsHeader.mapCenter[2] = cls.mapCenter[2];
                memset(&snapInfo, 0, sizeof(snapInfo));
                for (i = 0; i < 1024; ++i)
                {
                    ent = &LocalClientGlobals->entityBaselines[i];
                    if (ent->number)
                    {
                        MSG_WriteByte(&buf, 3u);

                        static constexpr entityState_s dummy{};
                        MSG_WriteEntity(&snapInfo, &buf, -90000, &dummy, ent, 1);
                    }
                }
                MSG_WriteByte(&buf, 7u);
                MSG_WriteLong(&buf, clc->clientNum);
                MSG_WriteLong(&buf, clc->checksumFeed);
                MSG_WriteByte(&buf, 7u);
                if (buf.cursize < 4)
                    MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 987, 0, "%s", "buf.cursize >= CL_DECODE_START");
                *(_DWORD *)compressedBuf = *(_DWORD *)buf.data;
                compressedSize = MSG_WriteBitsCompress(
                    0,
                    (const uint8_t *)buf.data + 4,
                    &(*compressedBuf)[4],
                    buf.cursize - 4,
                    sizeof(*compressedBuf) - 4)
                    + 4;
                if (compressedSize < 4)
                    Com_Error(ERR_DROP, "Overflow compressed msg buf writing demo gamestate");
                type = 0;
                FS_Write((char *)&type, 1u, clc->demofile);
                len = clc->serverMessageSequence;
                FS_Write((char *)&len, 4u, clc->demofile);
                len = compressedSize;
                FS_Write((char *)&len, 4u, clc->demofile);
                FS_Write((char *)compressedBuf, compressedSize, clc->demofile);
                CL_WriteAllDemoClientArchive(localClientNum);
                clc->lastClientArchiveIndex = LocalClientGlobals->clientArchiveIndex;
            }
            else
            {
                Com_PrintError(CON_CHANNEL_DONT_FILTER, "ERROR: couldn't open.\n");
            }
        }
        else
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "You must be in a level to record.\n");
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "record <demoname>\n");
    }
}

void CL_StopRecord_f()
{
    int32_t len; // [esp+0h] [ebp-Ch] BYREF
    clientConnection_t *clc; // [esp+4h] [ebp-8h]
    char type; // [esp+Bh] [ebp-1h] BYREF

    clc = CL_GetLocalClientConnection(0);
    if (clc->demorecording)
    {
        type = 0;
        FS_Write(&type, 1u, clc->demofile);
        len = -1;
        FS_Write((char*)&len, 4u, clc->demofile);
        FS_Write((char *)&len, 4u, clc->demofile);
        FS_FCloseFile(clc->demofile);
        clc->demofile = 0;
        clc->demorecording = 0;
        Com_Printf(CON_CHANNEL_DONT_FILTER, "Stopped demo.\n");
    }
    else
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "Not recording a demo.\n");
    }
}

void CL_PlayDemo_f()
{
    const char *v0; // eax
    const char *v1; // eax
    const char *v2; // eax
    const char *v3; // eax
    int32_t v4; // eax
    const char *v5; // eax
    char extension[32]; // [esp+24h] [ebp-134h] BYREF
    int32_t localClientNum; // [esp+44h] [ebp-114h]
    char name[260]; // [esp+48h] [ebp-110h] BYREF
    clientConnection_t *clc; // [esp+150h] [ebp-8h]
    const char *arg; // [esp+154h] [ebp-4h]

    if (Cmd_Argc() == 2)
    {
        if (com_sv_running->current.enabled)
        {
            Com_Printf(CON_CHANNEL_CLIENT, "listen server cannot play a demo.\n");
        }
        else
        {
            localClientNum = 0;
            CL_Disconnect(0);
            arg = Cmd_Argv(1);
            Com_sprintf(extension, 0x20u, ".dm_%d", 1);
            if (I_stricmp(&arg[strlen(arg) - (&extension[strlen(extension) + 1] - &extension[1])], extension))
                Com_sprintf(name, 0x100u, "demos/%s.dm_%d", arg, 1);
            else
                Com_sprintf(name, 0x100u, "demos/%s", arg);
            //if (localClientNum)
            //    MyAssertHandler(
            //        "c:\\trees\\cod3\\src\\client_mp\\client_mp.h",
            //        1112,
            //        0,
            //        "%s\n\t(localClientNum) = %i",
            //        "(localClientNum == 0)",
            //        localClientNum);
            clc = CL_GetLocalClientConnection(localClientNum);
            FS_FOpenFileRead(name, &clc->demofile);
            if (!clc->demofile)
            {
                v1 = va("EXE_ERR_NOT_FOUND %s", name);
                Com_Error(ERR_DROP, "%s", v1);
            }
            v2 = Cmd_Argv(1);
            I_strncpyz(clc->demoName, v2, 64);
            Con_Close(localClientNum);
            KISAK_NULLSUB();
            clientUIActives[localClientNum].connectionState = CA_CONNECTED;
            clc->demoplaying = 1;
            v3 = Cmd_Argv(0);
            v4 = I_stricmp(v3, "timedemo");
            clc->isTimeDemo = v4 == 0;
            clc->lastClientArchiveIndex = 0;
            v5 = Cmd_Argv(1);
            I_strncpyz(cls.servername, v5, 256);
            while (clientUIActives[localClientNum].connectionState >= CA_CONNECTED
                && clientUIActives[localClientNum].connectionState < CA_PRIMED)
                CL_ReadDemoMessage(localClientNum);
            clc->firstDemoFrameSkipped = 0;
        }
    }
    else
    {
        v0 = Cmd_Argv(0);
        Com_Printf(CON_CHANNEL_CLIENT, "%s <demoname>\n", v0);
    }
}

void CL_RconInit()
{
    rconGlob.password[0] = 0;
    rconGlob.host.type = NA_BAD;
}

void CL_RconLogin()
{
    const char *password; // [esp+14h] [ebp-4h]

    if (Cmd_Argc() == 3)
    {
        password = Cmd_Argv(2);
        if (strlen(password) < 24)
            memcpy(&rconGlob, password, strlen(password));
        else
            Com_Printf(CON_CHANNEL_CLIENT, "rcon password must be %i characters or less\n", 24);
    }
    else
    {
        Com_Printf(CON_CHANNEL_CLIENT, "USAGE: rcon login <password>\n");
    }
}

void CL_RconLogout()
{
    if (rconGlob.password[0])
        rconGlob.password[0] = 0;
    else
        Com_Printf(CON_CHANNEL_CLIENT, "Not logged in\n");
}

ping_t *CL_GetFreePing()
{
    ping_t *best; // [esp+0h] [ebp-18h]
    DWORD currentTime; // [esp+8h] [ebp-10h]
    int32_t oldest; // [esp+Ch] [ebp-Ch]
    int32_t i; // [esp+10h] [ebp-8h]
    int32_t ia; // [esp+10h] [ebp-8h]
    ping_t *pingptr; // [esp+14h] [ebp-4h]
    ping_t *pingptra; // [esp+14h] [ebp-4h]

    currentTime = Sys_Milliseconds();
    pingptr = cl_pinglist;
    for (i = 0; i < 16; ++i)
    {
        if (!pingptr->adr.port)
            goto LABEL_9;
        if (pingptr->time)
        {
            if (pingptr->time >= 500)
            {
            LABEL_9:
                pingptr->adr.port = 0;
                return pingptr;
            }
        }
        else if ((currentTime - pingptr->start) >= 500)
        {
            goto LABEL_9;
        }
        ++pingptr;
    }
    pingptra = cl_pinglist;
    best = cl_pinglist;
    oldest = 0x80000000;
    for (ia = 0; ia < 16; ++ia)
    {
        if ((currentTime - pingptra->start) > oldest)
        {
            oldest = currentTime - pingptra->start;
            best = pingptra;
        }
        ++pingptra;
    }
    return best;
}

void CL_Ping_f()
{
    netadr_t to; // [esp+0h] [ebp-20h] BYREF
    ping_t *pingptr; // [esp+18h] [ebp-8h]
    const char *server; // [esp+1Ch] [ebp-4h]

    if (Cmd_Argc() == 2)
    {
        memset(&to, 0, sizeof(to));
        server = Cmd_Argv(1);
        if (NET_StringToAdr((char*)server, &to))
        {
            pingptr = CL_GetFreePing();
            pingptr->adr = to;
            pingptr->start = Sys_Milliseconds();
            pingptr->time = 0;
            CL_SetServerInfoByAddress(pingptr->adr, 0, 0);
            NET_OutOfBandPrint(NS_CLIENT1, to, "getinfo xxx");
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "usage: ping [server]\n");
    }
}

void CL_RconHost()
{
    const char *hostName; // [esp+0h] [ebp-4h]

    if (Cmd_Argc() == 3)
    {
        hostName = Cmd_Argv(2);
        if (NET_StringToAdr((char*)hostName, &rconGlob.host))
        {
            if (rconGlob.host.type == NA_BAD)
                MyAssertHandler(".\\client_mp\\cl_main_pc_mp.cpp", 782, 1, "%s", "rconGlob.host.type != NA_BAD");
            if (!rconGlob.host.port)
                rconGlob.host.port = BigShort(28960);
        }
        else
        {
            Com_Printf(CON_CHANNEL_CLIENT, "bad host address\n");
            if (rconGlob.host.type != NA_BAD)
                MyAssertHandler(
                    ".\\client_mp\\cl_main_pc_mp.cpp",
                    779,
                    1,
                    "%s\n\t(rconGlob.host.type) = %i",
                    "(rconGlob.host.type == NA_BAD)",
                    rconGlob.host.type);
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_CLIENT, "USAGE: rcon host <address>\n");
    }
}

void CL_Rcon_f()
{
    const char *v0; // eax
    int32_t v1; // [esp-Ch] [ebp-450h]
    int32_t v2; // [esp-8h] [ebp-44Ch]
    connstate_t connstate; // [esp+10h] [ebp-434h]
    char message[1028]; // [esp+14h] [ebp-430h] BYREF
    int32_t maxlen; // [esp+418h] [ebp-2Ch]
    int32_t len; // [esp+41Ch] [ebp-28h]
    const clientConnection_t *clc; // [esp+420h] [ebp-24h]
    int32_t i; // [esp+424h] [ebp-20h]
    netadr_t to; // [esp+428h] [ebp-1Ch]
    const char *cmd; // [esp+440h] [ebp-4h]

    if (Cmd_Argc() < 2)
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "USAGE: rcon <command> <options...>\n");
        return;
    }
    cmd = Cmd_Argv(1);
    if (!I_stricmp(cmd, "login"))
    {
        CL_RconLogin();
        return;
    }
    if (!I_stricmp(cmd, "logout"))
    {
        CL_RconLogout();
        return;
    }
    if (!I_stricmp(cmd, "host"))
    {
        CL_RconHost();
        return;
    }
    if (!rconGlob.password[0])
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "You need to log in with 'rcon login <password>' before using rcon.\n");
        return;
    }
    maxlen = 1024;
    len = Com_AddToString("rcon ", message, 0, 1024, 0);
    len = Com_AddToString(rconGlob.password, message, len, maxlen, 0);
    for (i = 1; i < Cmd_Argc(); ++i)
    {
        len = Com_AddToString(" ", message, len, maxlen, 0);
        v2 = maxlen;
        v1 = len;
        v0 = Cmd_Argv(i);
        len = Com_AddToString(v0, message, v1, v2, 1);
    }
    if (len == maxlen)
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "rcon commands are limited to %i characters\n", maxlen - 1);
        return;
    }
    message[len] = 0;
    connstate = clientUIActives[0].connectionState;
    clc = CL_GetLocalClientConnection(0);
    if (connstate < CA_CONNECTED)
    {
        if (rconGlob.host.type == NA_BAD)
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "Can't determine rcon target.  You can fix this by either:\n");
            Com_Printf(CON_CHANNEL_DONT_FILTER, "1) Joining the server as a player.\n");
            Com_Printf(CON_CHANNEL_DONT_FILTER, "2) Setting the host server with 'rcon host <address>'.\n");
            return;
        }
        to = rconGlob.host;
    }
    else
    {
        to = clc->netchan.remoteAddress;
    }
    NET_OutOfBandData(NS_CLIENT1, to, (const unsigned char*)message, &message[strlen(message) + 1] - &message[1] + 1);
}

void CL_OpenedIWDList_f()
{
    char *v0; // eax

    v0 = FS_LoadedIwdNames();
    Com_Printf(CON_CHANNEL_DONT_FILTER, "Opened IWD Names: %s\n", v0);
}

void CL_ReferencedIWDList_f()
{
    char *v0; // eax

    v0 = FS_ReferencedIwdNames();
    Com_Printf(CON_CHANNEL_DONT_FILTER, "Referenced IWD Names: %s\n", v0);
}

void CL_UpdateLevelHunkUsage()
{
    int32_t v0; // eax
    const char *v1; // eax
    uint32_t v2; // eax
    int32_t handle; // [esp+20h] [ebp-130h] BYREF
    clientActive_t *LocalClientGlobals; // [esp+24h] [ebp-12Ch]
    const char *memlistfile; // [esp+28h] [ebp-128h]
    char *buf; // [esp+2Ch] [ebp-124h]
    int32_t localClientNum; // [esp+30h] [ebp-120h]
    int32_t len; // [esp+34h] [ebp-11Ch]
    char *outbuftrav; // [esp+38h] [ebp-118h]
    int32_t memusage; // [esp+3Ch] [ebp-114h]
    char outstr[256]; // [esp+40h] [ebp-110h] BYREF
    const char *token; // [esp+144h] [ebp-Ch]
    char *outbuf; // [esp+148h] [ebp-8h]
    const char *buftrav; // [esp+14Ch] [ebp-4h] BYREF

    memlistfile = "hunkusage.dat";
    memusage = Hunk_Used();
    localClientNum = 0;
    LocalClientGlobals = CL_GetLocalClientGlobals(0);
    len = FS_FOpenFileByMode((char*)"hunkusage.dat", &handle, FS_READ);
    if (len >= 0)
    {
        buf = (char*)Z_Malloc(len + 1, "CL_UpdateLevelHunkUsage", 10);
        memset(buf, 0, len + 1);
        outbuf = (char*)Z_Malloc(len + 1, "CL_UpdateLevelHunkUsage", 10);
        memset(outbuf, 0, len + 1);
        FS_Read((unsigned char*)buf, len, handle);
        FS_FCloseFile(handle);
        buftrav = buf;
        outbuftrav = outbuf;
        *outbuf = 0;
        while (1)
        {
            token = Com_Parse(&buftrav)->token;
            if (!token || !*token)
                break;
            if (I_stricmp(token, LocalClientGlobals->mapname))
            {
                I_strncat(outbuftrav, len + 1, token);
                I_strncat(outbuftrav, len + 1, " ");
                token = Com_Parse(&buftrav)->token;
                if (token && *token)
                {
                    I_strncat(outbuftrav, len + 1, token);
                    I_strncat(outbuftrav, len + 1, "\n");
                }
                else
                {
                    Com_Error(ERR_DROP, "EXE_ERR_HUNGUSAGE_CORRUPT");
                }
            }
            else
            {
                token = Com_Parse(&buftrav)->token;
                if (token)
                {
                    if (*token)
                    {
                        v0 = atoi(token);
                        if (v0 == memusage)
                        {
                            Z_Free(buf, 10);
                            Z_Free(outbuf, 10);
                            return;
                        }
                    }
                }
            }
        }
        handle = FS_FOpenFileWrite((char*)memlistfile);
        if (!handle)
        {
            v1 = va("EXE_ERR_CANT_CREATE %s", memlistfile);
            Com_Error(ERR_DROP, "%s", v1);
        }
        len = strlen(outbuf);
        v2 = FS_Write(outbuf, len, handle);
        if (v2 != len)
            Com_Error(ERR_DROP, "EXE_ERR_CANT_WRITE %s", memlistfile);
        FS_FCloseFile(handle);
        Z_Free(buf, 10);
        Z_Free(outbuf, 10);
    }
    FS_FOpenFileByMode((char*)memlistfile, &handle, FS_APPEND);
    if (!handle)
        Com_Error(ERR_DROP, "EXE_ERR_HUNKUSAGE_CANT_WRITE");
    Com_sprintf(outstr, 0x100u, "%s %i\n", LocalClientGlobals->mapname, memusage);
    FS_Write(outstr, &outstr[strlen(outstr) + 1] - &outstr[1], handle);
    FS_FCloseFile(handle);
    len = FS_FOpenFileByMode((char *)memlistfile, &handle, FS_READ);
    if (len >= 0)
        FS_FCloseFile(handle);
}

void CL_OpenScriptMenu_f()
{
    const char *menuName; // [esp+0h] [ebp-10h]
    const char *menuResponse; // [esp+4h] [ebp-Ch]
    int32_t menuIndex; // [esp+8h] [ebp-8h]
    const char *parentMenuName; // [esp+Ch] [ebp-4h]

    if (Cmd_Argc() == 3)
    {
        if (UI_AllowScriptMenuResponse(0))
        {
            if (cls.uiStarted)
            {
                parentMenuName = Cmd_Argv(1);
                menuResponse = Cmd_Argv(2);
                if (parentMenuName)
                {
                    if (menuResponse)
                    {
                        for (menuIndex = 0; menuIndex < 32; ++menuIndex)
                        {
                            menuName = CL_GetConfigString(0, menuIndex + CS_SCRIPT_MENUS);
                            if (*menuName)
                            {
                                if (!I_stricmp(parentMenuName, menuName))
                                    break;
                            }
                        }
                        if (menuIndex == 32)
                            menuIndex = -1;
                        Cbuf_AddText(0, va("cmd mr %i %i %s\n", Dvar_GetInt("sv_serverId"), menuIndex, menuResponse));
                    }
                }
            }
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "USAGE: openscriptmenu <parent menu name> <script menu response>\n");
        Com_Printf(CON_CHANNEL_DONT_FILTER, "EXAMPLE: openscriptmenu ingame changeweapon\n");
    }
}

void COM_WriteFinalStringEdFile(char *fromOSPath, char *toOSPath)
{
    uint8_t *buf; // [esp+0h] [ebp-Ch]
    int32_t len; // [esp+4h] [ebp-8h]
    FILE *f; // [esp+8h] [ebp-4h]
    FILE *fa; // [esp+8h] [ebp-4h]

    f = FS_FileOpenReadBinary(fromOSPath);
    if (f)
    {
        len = FS_FileGetFileSize(f);
        buf = (unsigned char*)malloc(len);
        if (FS_FileRead(buf, len, f) != len)
            Com_Error(ERR_FATAL, "Short read in COM_WriteFinalStringEdFile()");
        FS_FileClose(f);
        fa = FS_FileOpenWriteBinary(toOSPath);
        if (fa)
        {
            if (FS_FileWrite(buf, len, fa) != len)
                Com_Error(ERR_FATAL, "Short write in COM_WriteFinalStringEdFile()");
            FS_FileClose(fa);
            free(buf);
        }
        else
        {
            free(buf);
        }
    }
}

void Com_WriteLocalizedSoundAliasFiles()
{
    char stringEdFileName[256]; // [esp+10h] [ebp-218h] BYREF
    int32_t mark; // [esp+110h] [ebp-118h]
    const char **fileNames; // [esp+114h] [ebp-114h]
    char stringEdExternalFileName[256]; // [esp+118h] [ebp-110h] BYREF
    FILE *f; // [esp+21Ch] [ebp-Ch]
    int32_t i; // [esp+220h] [ebp-8h]
    int32_t fileCount; // [esp+224h] [ebp-4h] BYREF

    FS_BuildOSPath(
        (char*)fs_homepath->current.string,
        (char*)"../source_data/string_resources/subtitle.st",
        (char*)"",
        stringEdExternalFileName);
    stringEdExternalFileName[&stringEdExternalFileName[strlen(stringEdExternalFileName) + 1]
        - &stringEdExternalFileName[1]
        - 1] = 0;
    f = fopen(stringEdExternalFileName, "r+");
    if (f)
    {
        fclose(f);
        FS_BuildOSPath((char*)fs_basepath->current.string, fs_gamedir, (char*)"soundaliases/subtitle.st", stringEdFileName);
        FS_CopyFile(stringEdExternalFileName, stringEdFileName);
        if (FS_FileExists((char*)"soundaliases/subtitle.st"))
        {
            Com_Printf(CON_CHANNEL_SOUND, "Localizing sound alias subtitle text...\n");
            Com_Printf(CON_CHANNEL_SOUND, "Writing to StringEd file %s\n", stringEdExternalFileName);
            fileNames = FS_ListFiles("soundaliases", "csv", FS_LIST_PURE_ONLY, &fileCount);
            if (fileCount)
            {
                mark = Hunk_HideTempMemory();
                for (i = 0; i < fileCount; ++i)
                {
                    Com_ProcessSoundAliasFileLocalization((char*)fileNames[i], (char*)"all_mp");
                    Hunk_ClearTempMemory();
                }
                Hunk_ShowTempMemory(mark);
                FS_FreeFileList(fileNames);
                COM_WriteFinalStringEdFile(stringEdFileName, stringEdExternalFileName);
                FS_Remove(stringEdFileName);
                Com_Printf(CON_CHANNEL_SOUND, "done\n");
            }
            else
            {
                Com_PrintWarning(CON_CHANNEL_SOUND, "WARNING: can't find any sound alias files (soundaliases/*.csv)\n");
            }
        }
        else
        {
            Com_PrintWarning(CON_CHANNEL_SOUND, "WARNING: Could not make local copy of StringEd file %s\n", "soundaliases/subtitle.st");
        }
    }
    else
    {
        Com_PrintWarning(CON_CHANNEL_SOUND, "WARNING: Can not write to StringEd file %s\n", stringEdExternalFileName);
    }
}

void CL_CheckAutoUpdate()
{
    __int16 v0; // ax
    const char *v1; // eax
    int32_t rnd; // [esp+0h] [ebp-3Ch]
    netadr_t temp; // [esp+4h] [ebp-38h] BYREF
    const char *servername; // [esp+1Ch] [ebp-20h]
    int32_t i; // [esp+20h] [ebp-1Ch]
    int32_t validServerNum; // [esp+24h] [ebp-18h]
    const char *pszGoodServers[5]; // [esp+28h] [ebp-14h]

    validServerNum = 0;
    i = 0;
    if (!autoupdateChecked)
    {
        for (i = 0; i < 5; ++i)
        {
            if (NET_StringToAdr(cls.autoupdateServerNames[i], &temp))
                pszGoodServers[validServerNum++] = cls.autoupdateServerNames[i];
        }
        if (validServerNum)
        {
            rnd = rand() % validServerNum;
            servername = pszGoodServers[rnd];
            Com_DPrintf(CON_CHANNEL_CLIENT, "Resolving AutoUpdate Server... ");
            if (NET_StringToAdr((char*)servername, &cls.autoupdateServer))
                goto LABEL_17;
            Com_DPrintf(CON_CHANNEL_CLIENT, "\nCouldn't resolve first address, trying others... ");
            for (i = 1; i < validServerNum; ++i)
            {
                servername = pszGoodServers[(i + rnd) % validServerNum];
                if (NET_StringToAdr((char *)servername, &cls.autoupdateServer))
                {
                    Com_DPrintf(CON_CHANNEL_CLIENT, "\nAlternate server address resolved... ");
                    break;
                }
            }
            if (i != validServerNum)
            {
            LABEL_17:
                cls.autoupdateServer.port = BigShort(28960);
                v0 = BigShort(cls.autoupdateServer.port);
                Com_DPrintf(
                    CON_CHANNEL_CLIENT,
                    "%i.%i.%i.%i:%i\n",
                    cls.autoupdateServer.ip[0],
                    cls.autoupdateServer.ip[1],
                    cls.autoupdateServer.ip[2],
                    cls.autoupdateServer.ip[3],
                    v0);
                v1 = va("getUpdateInfo2 \"%s\" \"%s\" \"%s\"\n", "CoD4 MP", "1.0", CPUSTRING);
                NET_OutOfBandPrint(NS_CLIENT1, cls.autoupdateServer, v1);
                autoupdateChecked = 1;
            }
            else
            {
                Com_DPrintf(CON_CHANNEL_CLIENT, "\nFailed to resolve any Auto-update servers.\n");
                autoupdateChecked = 1;
            }
        }
        else
        {
            Com_DPrintf(CON_CHANNEL_CLIENT, "Couldn't resolve an AutoUpdate Server address.\n");
            autoupdateChecked = 1;
        }
    }
}

serverStatus_s *CL_GetServerStatus(netadr_t from)
{
    int32_t oldest; // [esp+0h] [ebp-10h]
    int32_t i; // [esp+4h] [ebp-Ch]
    int32_t ia; // [esp+4h] [ebp-Ch]
    int32_t ib; // [esp+4h] [ebp-Ch]
    int32_t oldestTime; // [esp+8h] [ebp-8h]

    for (i = 0; i < 16; ++i)
    {
        if (NET_CompareAdr(from, cl_serverStatusList[i].address))
            return &cl_serverStatusList[i];
    }
    for (ia = 0; ia < 16; ++ia)
    {
        if (cl_serverStatusList[ia].retrieved)
            return &cl_serverStatusList[ia];
    }
    oldest = -1;
    oldestTime = 0;
    for (ib = 0; ib < 16; ++ib)
    {
        if (oldest == -1 || cl_serverStatusList[ib].startTime < oldestTime)
        {
            oldest = ib;
            oldestTime = cl_serverStatusList[ib].startTime;
        }
    }
    if (oldest == -1)
        return &cl_serverStatusList[++serverStatusCount & 0xF];
    else
        return &cl_serverStatusList[oldest];
}

void CL_ServerStatus_f()
{
    connstate_t connstate; // [esp+0h] [ebp-28h]
    clientConnection_t *clc; // [esp+4h] [ebp-24h]
    serverStatus_s *serverStatus; // [esp+8h] [ebp-20h]
    netadr_t to; // [esp+Ch] [ebp-1Ch] BYREF
    const char *server; // [esp+24h] [ebp-4h]

    Com_Memset(&to, 0, 20);
    if (Cmd_Argc() == 2)
    {
        server = Cmd_Argv(1);
    }
    else
    {
        connstate = clientUIActives[0].connectionState;
        clc = CL_GetLocalClientConnection(0);
        if (connstate != CA_ACTIVE || clc->demoplaying)
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "Not connected to a server.\n");
            Com_Printf(CON_CHANNEL_DONT_FILTER, "Usage: serverstatus [server]\n");
            return;
        }
        server = cls.servername;
    }
    if (NET_StringToAdr((char*)server, &to))
    {
        NET_OutOfBandPrint(NS_CLIENT1, to, "getstatus");
        serverStatus = CL_GetServerStatus(to);
        serverStatus->address = to;
        serverStatus->print = 1;
        serverStatus->pending = 1;
    }
}

void CL_InitOnceForAllClients()
{
    DWORD v0; // eax
    DvarLimits min; // [esp+4h] [ebp-18h]
    DvarLimits mina; // [esp+4h] [ebp-18h]
    DvarLimits minb; // [esp+4h] [ebp-18h]
    DvarLimits minc; // [esp+4h] [ebp-18h]
    DvarLimits mind; // [esp+4h] [ebp-18h]
    DvarLimits mine; // [esp+4h] [ebp-18h]
    DvarLimits minf; // [esp+4h] [ebp-18h]
    DvarLimits ming; // [esp+4h] [ebp-18h]
    DvarLimits minh; // [esp+4h] [ebp-18h]
    DvarLimits mini; // [esp+4h] [ebp-18h]
    DvarLimits minj; // [esp+4h] [ebp-18h]
    DvarLimits mink; // [esp+4h] [ebp-18h]
    DvarLimits minl; // [esp+4h] [ebp-18h]
    int32_t i; // [esp+18h] [ebp-4h]

    v0 = Sys_MillisecondsRaw();
    srand(v0);
    Con_Init();
    CL_InitInput();
    cl_noprint = Dvar_RegisterBool("cl_noprint", false, DVAR_NOFLAG, "Print nothing to the console");
    for (i = 0; i < 5; ++i)
        customclass[i] = Dvar_RegisterString(customClassDvars[i], "", 1u, "Custom class name");
    onlinegame = Dvar_RegisterBool(
        "onlinegame",
        true,
        DVAR_CHEAT,
        "Current game is an online game with stats, custom classes, unlocks");
    Dvar_SetBool(onlinegame, 1);
    cl_hudDrawsBehindUI = Dvar_RegisterBool("cl_hudDrawsBehindUI", true, DVAR_NOFLAG, "Should the HUD draw when the UI is up?");
    cl_voice = Dvar_RegisterBool("cl_voice", true, DVAR_ARCHIVE | DVAR_USERINFO, "Use voice communications");
#if !defined(__vita__)
    kisak::client_run::RegisterDvars();
#endif
    cl_keyCodeOnly = Dvar_RegisterBool("cl_keyCodeOnly", false, DVAR_ARCHIVE,
        "Join remote servers with your CoD4 key code (codkey.txt in the home folder) even when Steam is running");
    xver = Dvar_RegisterString(
        "xver",
        xproto::kDefaultXver,
        DVAR_ARCHIVE,
        "CoD4x client sub-version sent in xproto connect userinfo (1-7 chars; ignored by legacy servers)");
    // KISAK: Steam_Init reads +set cl_steam from the command line before
    // Com_Init (src/universal/steam_optin.h). Registered so "cl_steam" shows
    // what the game started with. Not DVAR_INIT: the command line's own +set
    // runs again after start-up and would print "cl_steam is write protected"
    // for the very setting the player was told to use. A later change does
    // nothing, as the description says.
    Dvar_RegisterBool("cl_steam", false, DVAR_NOFLAG,
        "Join remote servers with Steam. Read only at start-up: start the game with +set cl_steam 1");
    min.value.max = 3600.0;
    min.value.min = 0.0;
    cl_timeout = Dvar_RegisterFloat("cl_timeout", 40.0, min, DVAR_NOFLAG, "Seconds with no received packets until a timeout occurs");
    mina.value.max = 3600.0;
    mina.value.min = 0.0;
    cl_connectTimeout = Dvar_RegisterFloat(
        "cl_connectTimeout",
        200.0,
        mina,
        DVAR_NOFLAG,
        "Timeout time in seconds while connecting to a server");
    cl_connectionAttempts = Dvar_RegisterInt(
        "cl_connectionAttempts",
        10,
        (DvarLimits)0x7FFFFFFF00000000LL,
        DVAR_NOFLAG,
        "Maximum number of connection attempts before aborting");
    cl_shownet = Dvar_RegisterInt("cl_shownet", 0, (DvarLimits)0x4FFFFFFFELL, DVAR_NOFLAG, "Display network debugging information");
    cl_shownuments = Dvar_RegisterBool("cl_shownuments", false, DVAR_NOFLAG, "Show the number of entities");
    cl_showServerCommands = Dvar_RegisterBool(
        "cl_showServerCommands",
        0,
        DVAR_NOFLAG,
        "Enable debugging information for server commands");
    cl_showSend = Dvar_RegisterBool("cl_showSend", false, DVAR_NOFLAG, "Enable debugging information for sent commands");
    cl_showTimeDelta = Dvar_RegisterBool("cl_showTimeDelta", false, DVAR_NOFLAG, "Enable debugging information for time delta");
    cl_freezeDemo = Dvar_RegisterBool(
        "cl_freezeDemo",
        false, 
        DVAR_NOFLAG,
        "cl_freezeDemo is used to lock a demo in place for single frame advances");
    cl_activeAction = Dvar_RegisterString("activeAction", "", DVAR_NOFLAG, "Action to execute in first frame");
    cl_avidemo = Dvar_RegisterInt("cl_avidemo", 0, (DvarLimits)0x7FFFFFFF00000000LL, DVAR_NOFLAG, "AVI demo frames per second");
    cl_forceavidemo = Dvar_RegisterBool("cl_forceavidemo", false, DVAR_NOFLAG, "Record AVI demo even if client is not active");
    minb.value.max = FLT_MAX;
    minb.value.min = -FLT_MAX;
    cl_yawspeed = Dvar_RegisterFloat("cl_yawspeed", 140.0, minb, DVAR_ARCHIVE, "Max yaw speed in degrees for game pad and keyboard");
    minc.value.max = FLT_MAX;
    minc.value.min = -FLT_MAX;
    cl_pitchspeed = Dvar_RegisterFloat("cl_pitchspeed", 140.0, minc, DVAR_ARCHIVE, "Max pitch speed in degrees for game pad");
    mind.value.max = FLT_MAX;
    mind.value.min = 0.0;
    cl_anglespeedkey = Dvar_RegisterFloat(
        "cl_anglespeedkey",
        1.5,
        mind,
        DVAR_NOFLAG,
        "Multiplier for max angle speed for game pad and keyboard");
    cl_maxpackets = Dvar_RegisterInt(
        "cl_maxpackets",
        30,
        (DvarLimits)0x640000000FLL,
        DVAR_ARCHIVE,
        "Maximum number of packets sent per frame");
    cl_packetdup = Dvar_RegisterInt("cl_packetdup", 1, (DvarLimits)0x500000000LL, DVAR_ARCHIVE, "Enable packet duplication");
    mine.value.max = 100.0f;
    mine.value.min = 0.0099999998f;
    cl_sensitivity = Dvar_RegisterFloat("sensitivity", 5.0f, mine, DVAR_ARCHIVE, "Mouse sensitivity");
    minf.value.max = 100.0f;
    minf.value.min = 0.0f;
    cl_mouseAccel = Dvar_RegisterFloat("cl_mouseAccel", 0.0f, minf, DVAR_ARCHIVE, "Mouse acceleration");
    cl_freelook = Dvar_RegisterBool("cl_freelook", true, DVAR_ARCHIVE, "Enable looking with mouse");
    cl_showMouseRate = Dvar_RegisterBool(
        "cl_showmouserate",
        false,
        DVAR_NOFLAG,
        "Print mouse rate debugging information to the console");
    cl_allowDownload = Dvar_RegisterBool("cl_allowDownload", true, DVAR_ARCHIVE, "Allow client downloads from the server");
    cl_wwwDownload = Dvar_RegisterBool("cl_wwwDownload", true, DVAR_ARCHIVE | DVAR_USERINFO, "Download files via HTTP");
    cl_talking = Dvar_RegisterBool("cl_talking", false, DVAR_NOFLAG, "Client is talking");
    cl_inGameVideo = Dvar_RegisterBool("r_inGameVideo", true, DVAR_ARCHIVE, "Allow in game cinematics");
    cl_serverStatusResendTime = Dvar_RegisterInt(
        "cl_serverStatusResendTime",
        750,
        (DvarLimits)0xE1000000000LL,
        DVAR_NOFLAG,
        "Time in milliseconds to resend a server status message");
    cl_bypassMouseInput = Dvar_RegisterBool(
        "cl_bypassMouseInput",
        0,
        DVAR_NOFLAG,
        "Bypass UI mouse input and send directly to the game");
    ming.value.max = 1.0f;
    ming.value.min = -1.0f;
    m_pitch = Dvar_RegisterFloat("m_pitch", 0.022f, ming, DVAR_ARCHIVE, "Default pitch");
    minh.value.max = 1.0f;
    minh.value.min = -1.0f;
    m_yaw = Dvar_RegisterFloat("m_yaw", 0.022f, minh, DVAR_ARCHIVE, "Default yaw");
    mini.value.max = 1.0f;
    mini.value.min = -1.0f;
    m_forward = Dvar_RegisterFloat("m_forward", 0.25f, mini, DVAR_ARCHIVE, "Forward speed in units per second");
    minj.value.max = 1.0f;
    minj.value.min = -1.0f;
    m_side = Dvar_RegisterFloat("m_side", 0.25f, minj, DVAR_ARCHIVE, "Sideways motion in units per second");
    m_filter = Dvar_RegisterBool("m_filter", false, DVAR_ARCHIVE, "Allow mouse movement smoothing");
    cl_motdString = Dvar_RegisterString("cl_motdString", "", DVAR_ROM, "Message of the day");
    cl_ingame = Dvar_RegisterBool("cl_ingame", 0, DVAR_ROM, "True if the game is active");
    Dvar_RegisterInt("cl_maxPing", 800, (DvarLimits)0x7D000000014LL, DVAR_ARCHIVE, "Maximum ping for the client");
    cl_profileTextHeight = Dvar_RegisterInt(
        "cl_profileTextHeight",
        19,
        (DvarLimits)0x6400000001LL,
        DVAR_NOFLAG,
        "Text size to draw the network profile data");
    cl_profileTextY = Dvar_RegisterInt(
        "cl_profileTextY",
        110,
        (DvarLimits)0x32000000000LL,
        DVAR_NOFLAG,
        "Y position to draw the profile data");
    name = Dvar_RegisterString("name", "", 3u, "Player name");
    Dvar_RegisterInt("rate", 25000, (DvarLimits)0x61A8000003E8LL, DVAR_ARCHIVE | DVAR_USERINFO, "Player's preferred baud rate");
    Dvar_RegisterInt("snaps", 20, (DvarLimits)0x1E00000001LL, DVAR_ARCHIVE | DVAR_USERINFO, "Snapshot rate");
    Dvar_RegisterBool("cl_punkbuster", 1, DVAR_ARCHIVE | DVAR_USERINFO | DVAR_INIT, "Determines whether PunkBuster is enabled");
    Dvar_RegisterString("password", "", DVAR_USERINFO, "password");
    nextdemo = Dvar_RegisterString("nextdemo", "", DVAR_NOFLAG, "The next demo to play");
    Dvar_RegisterBool("hud_enable", 1, DVAR_ARCHIVE, "Enable the HUD display");
    Dvar_RegisterBool("cg_blood", 1, DVAR_ARCHIVE, "Show blood");
    cl_updateavailable = Dvar_RegisterBool("cl_updateavailable", false, DVAR_ROM, "True if there is an available update");
    cl_updatefiles = Dvar_RegisterString("cl_updatefiles", "", DVAR_ROM, "The file that is being updated");
    cl_updateoldversion = Dvar_RegisterString("cl_updateoldversion", "", DVAR_ROM, "The version before update");
    cl_updateversion = Dvar_RegisterString("cl_updateversion", "", DVAR_ROM, "The updated version");
    cl_debugMessageKey = Dvar_RegisterBool("cl_debugMessageKey", false, DVAR_NOFLAG, "Enable message key debugging information");
    I_strncpyz(cls.autoupdateServerNames[0], "cod2update.activision.com", 64);
    I_strncpyz(cls.autoupdateServerNames[1], "cod2update2.activision.com", 64);
    I_strncpyz(cls.autoupdateServerNames[2], "cod2update3.activision.com", 64);
    I_strncpyz(cls.autoupdateServerNames[3], "cod2update4.activision.com", 64);
    I_strncpyz(cls.autoupdateServerNames[4], "cod2update5.activision.com", 64);
    motd = Dvar_RegisterString("motd", "", DVAR_NOFLAG, "Message of the day");
    mink.value.max = 80.0f;
    mink.value.min = -80.0f;
    vehDriverViewHeightMin = Dvar_RegisterFloat(
        "vehDriverViewHeightMin",
        -15.0f,
        mink,
        DVAR_ARCHIVE,
        "Min orbit altitude for driver's view");
    minl.value.max = 80.0f;
    minl.value.min = -80.0f;
    vehDriverViewHeightMax = Dvar_RegisterFloat(
        "vehDriverViewHeightMax",
        50.0f,
        minl,
        DVAR_ARCHIVE,
        "Max orbit altitude for driver's view");
    Cmd_AddCommandInternal("cmd", CL_ForwardToServer_f, &CL_ForwardToServer_f_VAR);
    Cmd_AddCommandInternal("configstrings", CL_Configstrings_f, &CL_Configstrings_f_VAR);
    Cmd_AddCommandInternal("clientinfo", CL_Clientinfo_f, &CL_Clientinfo_f_VAR);
    Cmd_AddCommandInternal("vid_restart", Cbuf_AddServerText_f, &CL_Vid_Restart_f_VAR);
    Cmd_AddServerCommandInternal("vid_restart", CL_Vid_Restart_f, &CL_Vid_Restart_f_VAR_SERVER);
    Cmd_AddCommandInternal("snd_restart", Cbuf_AddServerText_f, &CL_Snd_Restart_f_VAR);
    Cmd_AddServerCommandInternal("snd_restart", CL_Snd_Restart_f, &CL_Snd_Restart_f_VAR_SERVER);
    Cmd_AddCommandInternal("disconnect", Cbuf_AddServerText_f, &CL_Disconnect_f_VAR);
    Cmd_AddServerCommandInternal("disconnect", CL_Disconnect_f, &CL_Disconnect_f_VAR_SERVER);
    Cmd_AddCommandInternal("record", CL_Record_f, &CL_Record_f_VAR);
    Cmd_AddCommandInternal("stoprecord", CL_StopRecord_f, &CL_StopRecord_f_VAR);
    Cmd_AddCommandInternal("demo", Cbuf_AddServerText_f, &CL_PlayDemo_f_VAR_0);
    Cmd_AddServerCommandInternal("demo", CL_PlayDemo_f, &CL_PlayDemo_f_VAR_SERVER_0);
    Cmd_AddCommandInternal("timedemo", Cbuf_AddServerText_f, &CL_PlayDemo_f_VAR);
    Cmd_AddServerCommandInternal("timedemo", CL_PlayDemo_f, &CL_PlayDemo_f_VAR_SERVER);
    Cmd_SetAutoComplete("demo", "demos", "dm_1");
    Cmd_SetAutoComplete("timedemo", "demos", "dm_1");
    Cmd_AddCommandInternal("cinematic", CL_PlayCinematic_f, &CL_PlayCinematic_f_VAR);
    Cmd_AddCommandInternal("unskippablecinematic", CL_PlayUnskippableCinematic_f, &CL_PlayUnskippableCinematic_f_VAR);
    Cmd_SetAutoComplete("cinematic", "video", "roq");
    Cmd_AddCommandInternal("logo", CL_PlayLogo_f, &CL_PlayLogo_f_VAR);
    Cmd_AddCommandInternal("connect", Cbuf_AddServerText_f, &CL_Connect_f_VAR);
    Cmd_AddServerCommandInternal("connect", CL_Connect_f, &CL_Connect_f_VAR_SERVER);
    Cmd_AddCommandInternal("reconnect", Cbuf_AddServerText_f, &CL_Reconnect_f_VAR);
    Cmd_AddServerCommandInternal("reconnect", CL_Reconnect_f, &CL_Reconnect_f_VAR_SERVER);
    Cmd_AddCommandInternal("localservers", CL_LocalServers_f, &CL_LocalServers_f_VAR);
    Cmd_AddCommandInternal("globalservers", CL_GlobalServers_f, &CL_GlobalServers_f_VAR);
    CL_ProtectMasterDvars();
    CL_RconInit();
    Cmd_AddCommandInternal("rcon", CL_Rcon_f, &CL_Rcon_f_VAR);
    Cmd_AddCommandInternal("ping", Cbuf_AddServerText_f, &CL_Ping_f_VAR);
    Cmd_AddServerCommandInternal("ping", CL_Ping_f, &CL_Ping_f_VAR_SERVER);
    Cmd_AddCommandInternal("serverstatus", Cbuf_AddServerText_f, &CL_ServerStatus_f_VAR);
    Cmd_AddServerCommandInternal("serverstatus", CL_ServerStatus_f, &CL_ServerStatus_f_VAR_SERVER);
    Cmd_AddCommandInternal("setenv", CL_Setenv_f, &CL_Setenv_f_VAR);
    Cmd_AddCommandInternal("showip", CL_ShowIP_f, &CL_ShowIP_f_VAR);
    Cmd_AddCommandInternal("toggleMenu", CL_ToggleMenu_f, &CL_ToggleMenu_f_VAR);
    Cmd_AddCommandInternal("fs_openedList", CL_OpenedIWDList_f, &CL_OpenedIWDList_f_VAR);
    Cmd_AddCommandInternal("fs_referencedList", CL_ReferencedIWDList_f, &CL_ReferencedIWDList_f_VAR);
    Cmd_AddCommandInternal("updatehunkusage", CL_UpdateLevelHunkUsage, &CL_UpdateLevelHunkUsage_VAR);
    Cmd_AddCommandInternal("startSingleplayer", CL_startSingleplayer_f, &CL_startSingleplayer_f_VAR);
    Cmd_AddCommandInternal("parseBadPacket", CL_ParseBadPacket_f, &CL_ParseBadPacket_f_VAR);
    Cmd_AddCommandInternal("cubemapShot", CL_CubemapShot_f, &CL_CubemapShot_f_VAR);
    Cmd_AddCommandInternal("openScriptMenu", CL_OpenScriptMenu_f, &CL_OpenScriptMenu_f_VAR);
    Cmd_AddCommandInternal(
        "localizeSoundAliasFiles",
        Com_WriteLocalizedSoundAliasFiles,
        &Com_WriteLocalizedSoundAliasFiles_VAR);
    Cmd_AddCommandInternal("openmenu", UI_OpenMenu_f, &UI_OpenMenu_f_VAR);
    Cmd_AddCommandInternal("closemenu", UI_CloseMenu_f, &UI_CloseMenu_f_VAR);
    Cmd_AddCommandInternal("listmenus", UI_ListMenus_f, &UI_ListMenus_f_VAR);
    Cmd_AddCommandInternal("listmenuitems", UI_ListMenuItems_f, &UI_ListMenuItems_f_VAR);
    Cmd_AddCommandInternal(
        "selectStringTableEntryInDvar",
        CL_SelectStringTableEntryInDvar_f,
        &CL_SelectStringTableEntryInDvar_f_VAR);
    Cmd_AddCommandInternal("resetStats", KISAK_NULLSUB, &KISAK_NULLSUB_VAR);
    autoupdateChecked = 0;
    autoupdateStarted = 0;
#ifdef KISAK_PURE
    // LWSS: depending on network settings, the Sys_StringToSockaddr() can stall in the gethostbyname() winapi
    CL_CheckAutoUpdate();
#else
    autoupdateChecked = 1;
#endif
    CL_InitRef();
    SCR_Init();
    CG_RegisterDvars();
    Ragdoll_Register();
    cl_voiceCommunication.voicePacketCount = 0;
}

void CL_Disconnect_f()
{
    CL_DisconnectLocalClient(0);
}

int32_t CountBitsEnabled(uint32_t num)
{
    num -= (num >> 1) & 0x55555555;
    num = (num & 0x33333333) + ((num >> 2) & 0x33333333);
    num = (num + (num >> 4)) & 0x0F0F0F0F;
    num += num >> 8;
    num += num >> 16;

    return (int32_t)(num & 0x3F);
}

void CL_Init(int32_t localClientNum)
{
    Com_Printf(CON_CHANNEL_CLIENT, "----- Client Initialization -----\n");
    CL_ClearState(localClientNum);

    iassert(CountBitsEnabled(0xFFFFFFFF) == 32);
    iassert(CountBitsEnabled(0x00000000) == 0);
    iassert(CountBitsEnabled(0x11111111) == 8);
    iassert(CountBitsEnabled(0x77777777) == 24);

    CL_ClearMutedList();
    clientUIActive_t *clUI = CL_GetLocalClientUIGlobals(localClientNum);
    clUI->connectionState = CA_DISCONNECTED;
    cls.realtime = 0;
    clUI->active = 1;
    cl_serverLoadingMap = 0;
    cl_waitingOnServerToLoadMap[localClientNum] = 0;
    g_waitingForServer = 0;
    Cbuf_Execute(localClientNum, CL_ControllerIndexFromClientNum(localClientNum));
    clUI->isRunning = 1;
    Com_Printf(CON_CHANNEL_CLIENT, "----- Client Initialization Complete -----\n");
}

int32_t recursive;
void CL_Shutdown(int32_t localClientNum)
{
    if (!Sys_IsMainThread())
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 5246, 0, "%s", "Sys_IsMainThread()");
    Com_SyncThreads();
    Com_Printf(CON_CHANNEL_CLIENT, "----- CL_Shutdown -----\n");
    if (recursive)
    {
        printf("recursive shutdown\n");
    }
    else
    {
        recursive = 1;
        CL_Disconnect(localClientNum);
        if (CL_AllLocalClientsDisconnected())
        {
            CL_ShutdownDebugData();
            CL_ShutdownHunkUsers();
            SND_Shutdown();
            CL_ShutdownInput();
            Cmd_RemoveCommand("cmd");
            Cmd_RemoveCommand("configstrings");
            Cmd_RemoveCommand("clientinfo");
            Cmd_RemoveCommand("vid_restart");
            Cmd_RemoveCommand("snd_restart");
            Cmd_RemoveCommand("disconnect");
            Cmd_RemoveCommand("record");
            Cmd_RemoveCommand("demo");
            Cmd_RemoveCommand("cinematic");
            Cmd_RemoveCommand("logo");
            Cmd_RemoveCommand("stoprecord");
            Cmd_RemoveCommand("connect");
            Cmd_RemoveCommand("reconnect");
            Cmd_RemoveCommand("localservers");
            Cmd_RemoveCommand("globalservers");
            Cmd_RemoveCommand("rcon");
            Cmd_RemoveCommand("setenv");
            Cmd_RemoveCommand("ping");
            Cmd_RemoveCommand("serverstatus");
            Cmd_RemoveCommand("showip");
            Cmd_RemoveCommand("fs_openedList");
            Cmd_RemoveCommand("fs_referencedList");
            Cmd_RemoveCommand("updatehunkusage");
            Cmd_RemoveCommand("SaveTranslations");
            Cmd_RemoveCommand("SaveNewTranslations");
            Cmd_RemoveCommand("LoadTranslations");
            Cmd_RemoveCommand("startSingleplayer");
            Cmd_RemoveCommand("buyNow");
            Cmd_RemoveCommand("singlePlayLink");
            Cmd_RemoveCommand("setRecommended");
            Cmd_RemoveCommand("cubemapShot");
            Cmd_RemoveCommand("openScriptMenu");
            Cmd_RemoveCommand("openmenu");
            Cmd_RemoveCommand("closemenu");
            memset((uint8_t *)&cls, 0, sizeof(cls));
        }
        clientUIActives[localClientNum].isRunning = 0;
        recursive = 0;
        Com_Printf(CON_CHANNEL_CLIENT, "-----------------------\n");
    }
}

void CL_LocalServers_f()
{
    uint8_t b; // [esp+10h] [ebp-2Ch]
    int32_t j; // [esp+14h] [ebp-28h]
    int32_t i; // [esp+20h] [ebp-1Ch]
    int32_t ia; // [esp+20h] [ebp-1Ch]
    netadr_t to; // [esp+24h] [ebp-18h] BYREF

    Com_Printf(CON_CHANNEL_DONT_FILTER, "Scanning for servers on the local network...\n");
    cls.numlocalservers = 0;
    cls.pingUpdateSource = 0;
    for (i = 0; i < 128; ++i)
    {
        b = cls.localServers[i].dirty;
        Com_Memset((uint32_t *)&cls.localServers[i], 0, 148);
        cls.localServers[i].dirty = b;
    }
    Com_Memset((uint32_t *)&to, 0, 20);
    // KISAK: retail's challenge was "xxx"; each scan now sends its own token,
    // and only replies that echo it are listed (qcommon/master_server.h).
    char request[sizeof("getinfo ") + sizeof(cl_lanScan.token)];
    Com_sprintf(request, sizeof(request), "getinfo %s", CL_NewLanScanToken());
    for (ia = 0; ia < 2; ++ia)
    {
        for (j = 0; j < 4; ++j)
        {
            to.port = BigShort(j + 28960);
            to.type = NA_BROADCAST;
            NET_OutOfBandData(NS_CLIENT1, to, (const unsigned char*)request, strlen(request));
        }
    }
}

void CL_GetPing(int32_t n, char *buf, int32_t buflen, int32_t *pingtime)
{
    const char *str; // [esp+0h] [ebp-Ch]
    int32_t time; // [esp+4h] [ebp-8h]
    int32_t maxPing; // [esp+8h] [ebp-4h]

    if (cl_pinglist[n].adr.port)
    {
        str = NET_AdrToString(cl_pinglist[n].adr);
        I_strncpyz(buf, str, buflen);
        time = cl_pinglist[n].time;
        if (!time)
        {
            time = Sys_Milliseconds() - cl_pinglist[n].start;
            maxPing = Dvar_GetInt("cl_maxPing");
            if (maxPing < 100)
                maxPing = 100;
            if (time < maxPing)
                time = 0;
        }
        CL_SetServerInfoByAddress(cl_pinglist[n].adr, cl_pinglist[n].info, cl_pinglist[n].time);
        *pingtime = time;
    }
    else
    {
        *buf = 0;
        *pingtime = 0;
    }
}

void CL_ClearPing(uint32_t n)
{
    if (n < 0x10)
        cl_pinglist[n].adr.port = 0;
}

int32_t CL_GetPingQueueCount()
{
    int32_t i; // [esp+0h] [ebp-Ch]
    ping_t *pingptr; // [esp+4h] [ebp-8h]
    int32_t count; // [esp+8h] [ebp-4h]

    count = 0;
    pingptr = cl_pinglist;
    for (i = 0; i < 16; ++i)
    {
        if (pingptr->adr.port)
            ++count;
        ++pingptr;
    }
    return count;
}

int32_t CL_UpdateDirtyPings(int localClientNum, uint32_t source)
{
    serverInfo_t *v3; // edx
    ping_t *v4; // eax
    int32_t j; // [esp+4h] [ebp-420h]
    int32_t ja; // [esp+4h] [ebp-420h]
    serverInfo_t *server; // [esp+8h] [ebp-41Ch]
    int32_t max; // [esp+Ch] [ebp-418h]
    int32_t status; // [esp+10h] [ebp-414h]
    int32_t slots; // [esp+14h] [ebp-410h]
    int32_t i; // [esp+18h] [ebp-40Ch]
    int32_t ia; // [esp+18h] [ebp-40Ch]
    char buff[1024]; // [esp+1Ch] [ebp-408h] BYREF
    int32_t pingTime; // [esp+420h] [ebp-4h] BYREF

    status = 0;

    if (CL_GetLocalClientConnectionState(localClientNum) != CA_DISCONNECTED)
        return 0;

    if (source > 2)
        return 0;
    cls.pingUpdateSource = source;
    slots = CL_GetPingQueueCount();
    if (slots < 16)
    {
        if (source)
        {
            if (source == 1)
            {
                server = cls.globalServers;
                max = cls.numglobalservers;
            }
            else
            {
                server = cls.favoriteServers;
                max = cls.numfavoriteservers;
            }
        }
        else
        {
            server = cls.localServers;
            max = cls.numlocalservers;
        }
        if (!server)
            MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 5592, 0, "%s", "server != NULL");
        for (i = 0; i < max; ++i)
        {
            if (server[i].dirty && server[i].ping == -1)
            {
                if (slots >= 16)
                    break;
                for (j = 0; j < 16 && (!cl_pinglist[j].adr.port || !NET_CompareAdr(cl_pinglist[j].adr, server[i].adr)); ++j)
                    ;
                if (j >= 16)
                {
                    status = 1;
                    for (ja = 0; ja < 16 && cl_pinglist[ja].adr.port; ++ja)
                        ;
                    v3 = &server[i];
                    v4 = &cl_pinglist[ja];
                    v4->adr.type = v3->adr.type;
                    *(uint32_t *)v4->adr.ip = *(uint32_t *)v3->adr.ip;
                    *(uint32_t *)&v4->adr.port = *(uint32_t *)&v3->adr.port;
                    *(uint32_t *)&v4->adr.ipx[2] = *(uint32_t *)&v3->adr.ipx[2];
                    *(uint32_t *)&v4->adr.ipx[6] = *(uint32_t *)&v3->adr.ipx[6];
                    cl_pinglist[ja].start = Sys_Milliseconds();
                    cl_pinglist[ja].time = 0;
                    cl_pinglist[ja].info[0] = 0;
                    NET_OutOfBandPrint((netsrc_t)localClientNum, cl_pinglist[ja].adr, "getinfo xxx");
                    ++slots;
                }
            }
        }
    }
    if (slots)
        status = 1;
    for (ia = 0; ia < 16; ++ia)
    {
        if (cl_pinglist[ia].adr.port)
        {
            CL_GetPing(ia, buff, 1024, &pingTime);
            if (pingTime)
            {
                CL_ClearPing(ia);
                status = 1;
            }
        }
    }
    return status;
}


void CL_ShowIP_f()
{
    Sys_ShowIP();
}

void CL_SetupForNewServerMap(char *pszMapName, char *pszGametype)
{
    int32_t localClientNum; // [esp+0h] [ebp-4h]

    Com_Printf(CON_CHANNEL_CLIENT, "Server changing map %s, gametype %s\n", pszMapName, pszGametype);
    if (!com_sv_running->current.enabled)
        Cbuf_ExecuteBuffer(0, 0, "selectStringTableEntryInDvar mp/didyouknow.csv 0 didyouknow");
    if (!*pszMapName || !*pszGametype)
        MyAssertHandler(".\\client_mp\\cl_main_mp.cpp", 5786, 0, "%s", "pszMapName[0] && pszGametype[0]");
    cl_serverLoadingMap = 1;
    for (localClientNum = 0; localClientNum < 1; ++localClientNum)
        cl_waitingOnServerToLoadMap[localClientNum] = 0;
    if (!com_sv_running->current.enabled)
    {
        com_expectedHunkUsage = 0;
        g_waitingForServer = 1;
        UI_SetMap((char *)"", (char *)"");
        LoadMapLoadscreen(pszMapName);
        UI_SetMap(pszMapName, pszGametype);
    }
    SCR_UpdateScreen();
}

bool CL_IsServerLoadingMap()
{
    return cl_serverLoadingMap;
}

bool CL_IsWaitingOnServerToLoadMap(int32_t localClientNum)
{
    if (localClientNum)
        MyAssertHandler(
            ".\\client_mp\\cl_main_mp.cpp",
            5838,
            0,
            "localClientNum doesn't index STATIC_MAX_LOCAL_CLIENTS\n\t%i not in [0, %i)",
            localClientNum,
            1);
    return cl_waitingOnServerToLoadMap[localClientNum];
}

void CL_SetWaitingOnServerToLoadMap(int32_t localClientNum, bool waiting)
{
    if (localClientNum)
        MyAssertHandler(
            ".\\client_mp\\cl_main_mp.cpp",
            5845,
            0,
            "localClientNum doesn't index STATIC_MAX_LOCAL_CLIENTS\n\t%i not in [0, %i)",
            localClientNum,
            1);
    cl_waitingOnServerToLoadMap[localClientNum] = waiting;
}



void CL_DrawTextPhysicalWithEffects(
    const char *text,
    int32_t maxChars,
    Font_s *font,
    float x,
    float y,
    float xScale,
    float yScale,
    const float *color,
    int32_t style,
    const float *glowColor,
    Material *fxMaterial,
    Material *fxMaterialGlow,
    int32_t fxBirthTime,
    int32_t fxLetterTime,
    int32_t fxDecayStartTime,
    int32_t fxDecayDuration)
{
    R_AddCmdDrawTextWithEffects(
        text,
        maxChars,
        font,
        x,
        y,
        xScale,
        yScale,
        0.0,
        color,
        style,
        glowColor,
        fxMaterial,
        fxMaterialGlow,
        fxBirthTime,
        fxLetterTime,
        fxDecayStartTime,
        fxDecayDuration);
}

void CL_DrawText(
    const ScreenPlacement *scrPlace,
    const char *text,
    int32_t maxChars,
    Font_s *font,
    float x,
    float y,
    int32_t horzAlign,
    int32_t vertAlign,
    float xScale,
    float yScale,
    const float *color,
    int32_t style)
{
    ScrPlace_ApplyRect(scrPlace, &x, &y, &xScale, &yScale, horzAlign, vertAlign);
    R_AddCmdDrawText(text, maxChars, font, x, y, xScale, yScale, 0.0, color, style);
}

void CL_DrawTextRotate(
    const ScreenPlacement *scrPlace,
    const char *text,
    int32_t maxChars,
    Font_s *font,
    float x,
    float y,
    float rotation,
    int32_t horzAlign,
    int32_t vertAlign,
    float xScale,
    float yScale,
    const float *color,
    int32_t style)
{
    ScrPlace_ApplyRect(scrPlace, &x, &y, &xScale, &yScale, horzAlign, vertAlign);
    R_AddCmdDrawText(text, maxChars, font, x, y, xScale, yScale, rotation, color, style);
}

void CL_DrawTextPhysicalWithCursor(
    char *text,
    int32_t maxChars,
    Font_s *font,
    float x,
    float y,
    float xScale,
    float yScale,
    const float *color,
    int32_t style,
    int32_t cursorPos,
    char cursor)
{
    R_AddCmdDrawTextWithCursor(text, maxChars, font, x, y, xScale, yScale, 0.0, color, style, cursorPos, cursor);
}

void CL_DrawTextWithCursor(
    const ScreenPlacement *scrPlace,
    const char *text,
    int32_t maxChars,
    Font_s *font,
    float x,
    float y,
    int32_t horzAlign,
    int32_t vertAlign,
    float xScale,
    float yScale,
    const float *color,
    int32_t style,
    int32_t cursorPos,
    char cursor)
{
    ScrPlace_ApplyRect(scrPlace, &x, &y, &xScale, &yScale, horzAlign, vertAlign);
    R_AddCmdDrawTextWithCursor(text, maxChars, font, x, y, xScale, yScale, 0.0, color, style, cursorPos, cursor);
}

bool CL_ShouldDisplayHud(int32_t localClientNum)
{
    if (cl_hudDrawsBehindUI->current.enabled)
        return true;

    clientUIActive_t *clUI = CL_GetLocalClientUIGlobals(localClientNum);

    return (clUI->keyCatchers & KEYCATCH_UI) == 0 || clUI->displayHUDWithKeycatchUI;
}

bool CL_IsUIActive(int32_t localClientNum)
{
    clientUIActive_t *clUI = CL_GetLocalClientUIGlobals(localClientNum);

    return (clUI->keyCatchers & KEYCATCH_UI) != 0;
}

Font_s *CL_RegisterFont(const char *fontName, int32_t imageTrack)
{
    return R_RegisterFont(fontName, imageTrack);
}

void CL_UpdateSound()
{
    PROF_SCOPED("update sound");
    SysPerfScope perfScope(SYS_PERF_PROBE_CLIENT_SOUND);

    SND_PlayFXSounds();
    SND_UpdateLoopingSounds();
    SND_Update();
}

float (*CL_GetMapCenter())[3]
{
    return (float (*)[3])cls.mapCenter;
}

int32_t CL_GetLocalClientActiveCount()
{
    return 1;
}

void CL_InitDedicated()
{
    GfxConfiguration config; // [esp+0h] [ebp-30h] BYREF

    if (!onlinegame)
        onlinegame = Dvar_RegisterBool(
            "onlinegame",
            1,
            DVAR_CHEAT,
            "Current game is an online game with stats, custom classes, unlocks");
    SetupGfxConfig(&config);
    CL_SetFastFileNames(&config, 1);
    R_MakeDedicated(&config);
    Sys_HideSplashWindow();
    Sys_ShowConsole();
    Sys_NormalExit();
}
