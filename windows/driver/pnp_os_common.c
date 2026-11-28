/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Shared OS boundary. This exact file is linked into the driver and into the
 * host tests, so mode selection, interface acquisition, BAR0 selection,
 * firmware lookup, message formatting and the status record are all
 * exercised on the host. */
#include "pnp_os.h"
#include "pnp_txn.h"
#include "pnp_unlock.h"

/* BUS_INTERFACE_STANDARD has been version 1 since wdmid.h; current WDK
 * headers only define the PCI-specific versions. */
#define GU_BUS_INTERFACE_VERSION 1
#define GU_BAR0_MIN 0x842000ull		/* covers SEC2 FALCON2 + 0x1000 */
#define GU_BAR0_MAX 0x10000000ull

const char *const GuOsAssetNames[GU_OS_ASSET_COUNT] = {
	"gsp_ga10x.bin",
	"booter_load_ga102.bin",
	"v67-ga102-610.43.03.bin",
	"gsp_boot_ga102.bin",
	"gsp_boot_desc_ga102.bin",
};

#include "pnp_retry.h"
/* Modified 2026-11-28: bounded automatic retry journal, spent only at Fill. */
static struct gu_retry_record GuRetry;
static struct gu_cold_load GuColdLoad;
static volatile LONG GuColdClaimed, GuTraceBusy, GuTraceDropped;
static WDFDRIVER GuColdDriver;
static BOOLEAN GuTraceActive, GuTokenAttempted;
static NTSTATUS GuTokenStatus;
static struct gu_startup_record GuTrace;
/* Mode 4: one attempt per driver load. General tracing does not flush the
 * hive; the attempt token itself has explicit persistence/late-flush paths. */
static BOOLEAN GuNoFlush;
static struct gu_attempt GuAttempt;
static volatile LONG GuAttemptClaimed;
const struct gu_cold_load *GuOsColdLoad(void) { return &GuColdLoad; }
BOOLEAN GuOsColdClaim(void) { return InterlockedCompareExchange(&GuColdClaimed, 1, 0) == 0; }
BOOLEAN GuOsAttemptClaim(void) { return InterlockedCompareExchange(&GuAttemptClaimed, 1, 0) == 0; }
BOOLEAN GuOsAttemptActive(void) { return GuAttempt.Latched; }
const struct gu_attempt *GuOsAttempt(void) { return &GuAttempt; }
const struct gu_startup_record *GuStartupGet(void) { return &GuTrace; }
/* Age of an arming time in whole seconds, or ~0u when it lies in the future
 * beyond what clock corrections between arming and this load can explain. */
static ULONG GuOsAttemptAge(u64 Now, u64 Arm)
{
    if (Arm>Now) {
        if (Arm-Now>GU_ATTEMPT_CLOCK_SLACK) return ~0u;
        return 0;
    }
    if ((Now-Arm)/10000000ull >= ~0u) return ~0u;
    return (ULONG)((Now-Arm)/10000000ull);
}
/* A next-boot ticket has no five-minute expiry. It is valid only in a
 * kernel boot which began strictly after the durable arming time. A driver
 * reload or sleep/resume in the arming boot cannot spend it. Clock rollback
 * and uncertain boot identity fail closed. */
static BOOLEAN GuAttemptTimeValid(u64 now,u64 boot,u64 arm,ULONG policy)
{
    ULONG age=GuOsAttemptAge(now,arm);
    if (!arm || age==~0u) return FALSE;
    if (policy==GU_UNLOCK_NEXT_BOOT || policy==GU_UNLOCK_BOOT_RETRY) return boot && boot<=now && now-boot<=120ull*10000000ull && arm<boot && arm<=now;
    return age<=GU_ATTEMPT_FRESH_SECONDS;
}
static void GuTraceAppend(ULONG code, NTSTATUS status, ULONG a, ULONG b, ULONG c, ULONG d)
{
    struct gu_startup_event e;
    u64 now = GuOsClockUs();
    e.Code=code; e.Status=(ULONG)status; e.A=a; e.B=b; e.C=c; e.D=d;
    e.TimeLo=(ULONG)now; e.TimeHi=(ULONG)(now>>32);
    if (GuTrace.Total != ~0u) GuTrace.Total++;
    if (GuTrace.Count < GU_STARTUP_CAPACITY) GuTrace.Events[GuTrace.Count++]=e;
    else (void)InterlockedIncrement(&GuTraceDropped);
    GuTrace.Latest=e;
}
static NTSTATUS GuTraceWrite(WDFKEY key)
{
    DECLARE_CONST_UNICODE_STRING(latest, L"StartupLatest");
    DECLARE_CONST_UNICODE_STRING(trial1, L"StartupTrial1");
    DECLARE_CONST_UNICODE_STRING(trial2, L"StartupTrial2");
    static const PCWSTR slots[GU_STARTUP_SLOTS]={L"Startup0",L"Startup1",L"Startup2",L"Startup3",L"Startup4",L"Startup5",L"Startup6",L"Startup7"};
    UNICODE_STRING slot;
    NTSTATUS status;
    GuTrace.Dropped=(ULONG)InterlockedCompareExchange(&GuTraceDropped,0,0);
    GuTrace.PersistStatus=(ULONG)STATUS_SUCCESS;
    status=WdfRegistryAssignValue(key,&latest,REG_BINARY,sizeof(GuTrace),&GuTrace);
    if (status==STATUS_SUCCESS && GuTrace.Sequence) {
        RtlInitUnicodeString(&slot,slots[(GuTrace.Sequence-1u)%GU_STARTUP_SLOTS]);
        status=WdfRegistryAssignValue(key,&slot,REG_BINARY,sizeof(GuTrace),&GuTrace);
    }
    /* Verified consumption receipts survive later ring rollover/inert loads. */
    if (status==STATUS_SUCCESS && GuTrace.Consumed && GuTrace.Index>=1 && GuTrace.Index<=2)
        status=WdfRegistryAssignValue(key,GuTrace.Index==1 ? &trial1 : &trial2,REG_BINARY,sizeof(GuTrace),&GuTrace);
    GuTrace.PersistStatus=(ULONG)status;
    return status;
}
NTSTATUS GuStartupEvent(ULONG code, NTSTATUS status, ULONG a, ULONG b, ULONG c, ULONG d)
{
    WDFKEY key=NULL;
    NTSTATUS saved;
    if (!GuTraceActive) return STATUS_SUCCESS;
    if (InterlockedCompareExchange(&GuTraceBusy,1,0)) {
        (void)InterlockedIncrement(&GuTraceDropped); return STATUS_DEVICE_NOT_READY;
    }
    GuTraceAppend(code,status,a,b,c,d);
    saved=WdfDriverOpenParametersRegistryKey(GuColdDriver,KEY_QUERY_VALUE|KEY_SET_VALUE,WDF_NO_OBJECT_ATTRIBUTES,&key);
    if (saved==STATUS_SUCCESS) { saved=GuTraceWrite(key); WdfRegistryClose(key); }
    else GuTrace.PersistStatus=(ULONG)saved;
    if (saved==STATUS_SUCCESS && InterlockedCompareExchange(&GuTraceDropped,0,0)) saved=STATUS_DATA_ERROR;
    (void)InterlockedExchange(&GuTraceBusy,0);
    return saved;
}
/* Entry flushing is diagnostic: early hive I/O can be unavailable. Only
 * that flush result may be deferred; key/write/sequence/trace-loss failures
 * still refuse admission. Fill calls the strict public commit below. */
static NTSTATUS GuStartupCommitInternal(BOOLEAN RequireFlush)
{
    WDFKEY key=NULL;
    NTSTATUS status, saved;
    if (!GuTraceActive || GuTrace.SequenceStatus!=(ULONG)STATUS_SUCCESS || !GuTrace.Sequence ||
        InterlockedCompareExchange(&GuTraceDropped,0,0)) return STATUS_DEVICE_NOT_READY;
    if (InterlockedCompareExchange(&GuTraceBusy,1,0)) {
        (void)InterlockedIncrement(&GuTraceDropped); return STATUS_DEVICE_NOT_READY;
    }
    status=WdfDriverOpenParametersRegistryKey(GuColdDriver,KEY_QUERY_VALUE|KEY_SET_VALUE,WDF_NO_OBJECT_ATTRIBUTES,&key);
    if (status==STATUS_SUCCESS) {
        status=GuTraceWrite(key);
        if (status==STATUS_SUCCESS) {
            /* General tracing does not flush in mode 4. The token's separate
             * persistence gate can flush or use its write-through marker. */
            if (GuNoFlush) {
                saved=STATUS_NOT_SUPPORTED;	/* recorded as: not issued */
                GuTrace.FlushStatus=(ULONG)saved;
            } else {
                saved=ZwFlushKey(WdfRegistryWdmGetHandle(key));
                GuTrace.FlushStatus=(ULONG)saved;
                GuTraceAppend(GU_ST_TRACE_FLUSH,saved,0,0,0,0);
                if (RequireFlush) status=saved;
            }
        }
        /* This return status becomes durable with the next successful hive
         * flush (the required device journal precedes every MSE/MMIO span). */
        saved=GuTraceWrite(key);
        if (saved!=STATUS_SUCCESS && status==STATUS_SUCCESS) status=saved;
        if (status==STATUS_SUCCESS && InterlockedCompareExchange(&GuTraceDropped,0,0)) status=STATUS_DATA_ERROR;
        WdfRegistryClose(key);
    }
    (void)InterlockedExchange(&GuTraceBusy,0);
    return status;
}
NTSTATUS GuStartupCommit(void) { return GuStartupCommitInternal(TRUE); }
static NTSTATUS GuStartupBegin(WDFDRIVER driver, NTSTATUS mode_status, ULONG mode)
{
    DECLARE_CONST_UNICODE_STRING(sequenceName,L"ColdTraceSequence");
    WDFKEY key=NULL;
    ULONG sequence=0;
    u64 now,boot;
    NTSTATUS status, saved;
    GuTraceActive=TRUE; GuColdDriver=driver;
    RtlZeroMemory(&GuTrace,sizeof(GuTrace));
    (void)InterlockedExchange(&GuTraceBusy,0); (void)InterlockedExchange(&GuTraceDropped,0);
    GuTrace.Magic=GU_STARTUP_MAGIC; GuTrace.Version=1; GuTrace.Bytes=sizeof(GuTrace);
    GuTrace.ModeInitial=mode; GuTrace.BudgetBefore=GuTrace.Remaining=~0u;
    GuTrace.SequenceStatus=GuTrace.FlushStatus=GuTrace.PersistStatus=(ULONG)STATUS_DEVICE_NOT_READY;
    GuOsTimeIdentity(&now,&boot);
    GuColdLoad.SystemTime=now; GuColdLoad.BootTime=boot;
    GuTrace.LoadTimeLo=(ULONG)now;GuTrace.LoadTimeHi=(ULONG)(now>>32);
    GuTrace.BootTimeLo=(ULONG)boot;GuTrace.BootTimeHi=(ULONG)(boot>>32);
    GuTraceAppend(GU_ST_LOAD,STATUS_SUCCESS,0,0,0,0);
    GuTraceAppend(GU_ST_MODE_QUERY,mode_status,mode,0,0,0);
    status=WdfDriverOpenParametersRegistryKey(driver,KEY_QUERY_VALUE|KEY_SET_VALUE,WDF_NO_OBJECT_ATTRIBUTES,&key);
    if (status!=STATUS_SUCCESS) { GuTrace.PersistStatus=(ULONG)status; return status; }
    status=WdfRegistryQueryULong(key,&sequenceName,&sequence);
    GuTraceAppend(GU_ST_SEQUENCE_QUERY,status,sequence,0,0,0);
    if (status==STATUS_OBJECT_NAME_NOT_FOUND) status=STATUS_SUCCESS;
    if (status==STATUS_SUCCESS && sequence==~0u) status=STATUS_INVALID_DEVICE_STATE;
    if (status==STATUS_SUCCESS) {
        status=WdfRegistryAssignULong(key,&sequenceName,sequence+1u);
        if (status==STATUS_SUCCESS) GuTrace.Sequence=sequence+1u;
        GuTraceAppend(GU_ST_SEQUENCE_WRITE,status,sequence+1u,0,0,0);
    }
    GuTrace.SequenceStatus=(ULONG)status;
    saved=GuTraceWrite(key);WdfRegistryClose(key);
    if (status!=STATUS_SUCCESS) return status;
    if (saved!=STATUS_SUCCESS) return saved;
    return GuStartupCommitInternal(FALSE);
}
#ifdef GU_UNLOCK_BUILD
static NTSTATUS GuRetryRead(WDFKEY key,struct gu_retry_record *r)
{
    DECLARE_CONST_UNICODE_STRING(name,L"BootRetryJournal");
    ULONG length=0,type=0;
    NTSTATUS status=WdfRegistryQueryValue(key,&name,sizeof(*r),r,&length,&type);
    if(status!=STATUS_SUCCESS) return status;
    return length==sizeof(*r) && type==REG_BINARY && GuRetryValid(r) ? STATUS_SUCCESS : STATUS_DATA_ERROR;
}
static NTSTATUS GuRetryAdmit(WDFKEY key,ULONG mode,ULONG lo,ULONG hi,ULONG armlo,ULONG armhi,u64 now,u64 boot)
{
    DECLARE_CONST_UNICODE_STRING(enabledName,L"AutoBootEnabled");
    ULONG enabled=0; NTSTATUS status=GuRetryRead(key,&GuRetry);
    if(status==STATUS_SUCCESS) status=WdfRegistryQueryULong(key,&enabledName,&enabled);
    if(status==STATUS_SUCCESS && (enabled!=1 || GuRetry.SessionLo!=lo || GuRetry.SessionHi!=hi ||
       GuRetry.ArmLo!=armlo || GuRetry.ArmHi!=armhi || GuRetry.Used>=GU_RETRY_MAX ||
       !GuAttemptTimeValid(now,boot,GuRetryArm(&GuRetry),GU_UNLOCK_BOOT_RETRY) ||
       (mode!=GU_MODE_UNLOCK_ATTEMPT && !(mode==GU_MODE_INERT && GuRetry.Used)) ||
       (GuRetry.Used && boot<=GuRetryBoot(&GuRetry)+50000000ull) || !GuRetryId(&GuRetry,GuRetry.Used+1)))
        status=STATUS_INVALID_DEVICE_STATE;
    (void)GuStartupEvent(GU_ST_RETRY_ADMIT,status,GuRetry.Used,GU_RETRY_MAX,(ULONG)boot,(ULONG)(boot>>32));
    return status;
}
#endif
ULONG GuOsReadMode(WDFDRIVER Driver)
{
    DECLARE_CONST_UNICODE_STRING(modeName,L"Mode");
    DECLARE_CONST_UNICODE_STRING(budgetName,L"ColdLoadsRemaining");
    DECLARE_CONST_UNICODE_STRING(loName,L"ColdTrialLo");
    DECLARE_CONST_UNICODE_STRING(hiName,L"ColdTrialHi");
    WDFKEY key=NULL;
    ULONG mode=GU_MODE_INERT,budget=0,lo=0,hi=0,initial=GU_MODE_INERT,policy=0;
    BOOLEAN retry=FALSE;
    NTSTATUS status,trace;
    RtlZeroMemory(&GuColdLoad,sizeof(GuColdLoad));
    RtlZeroMemory(&GuAttempt,sizeof(GuAttempt));
    RtlZeroMemory(&GuRetry,sizeof(GuRetry));
    GuNoFlush=FALSE;
    GuTraceActive=FALSE;GuTokenAttempted=FALSE;GuTokenStatus=STATUS_DEVICE_NOT_READY;
    (void)InterlockedExchange(&GuColdClaimed,0);
    (void)InterlockedExchange(&GuAttemptClaimed,0);
    if (!Driver) return GU_MODE_INERT;
    status=WdfDriverOpenParametersRegistryKey(Driver,KEY_QUERY_VALUE,WDF_NO_OBJECT_ATTRIBUTES,&key);
    if (status==STATUS_SUCCESS) status=WdfRegistryQueryULong(key,&modeName,&mode);
    initial=mode;
#ifdef GU_UNLOCK_BUILD
    if(status==STATUS_SUCCESS && (mode==0 || mode==4)) {
        DECLARE_CONST_UNICODE_STRING(policyName,L"AttemptPolicy");
        if(WdfRegistryQueryULong(key,&policyName,&policy)==STATUS_SUCCESS && policy==GU_UNLOCK_BOOT_RETRY) retry=TRUE;
    }
#else
    UNREFERENCED_PARAMETER(policy);UNREFERENCED_PARAMETER(initial);
#endif
    /* Mode 4 and automatic-retry admission suppress general entry flushes. */
    GuNoFlush = status==STATUS_SUCCESS && ((mode==GU_MODE_UNLOCK_ATTEMPT && GuOsModeEnabled(mode)) || retry);
    trace=GuStartupBegin(Driver,status,mode);
    if (status!=STATUS_SUCCESS || !GuOsModeEnabled(mode)) mode=GU_MODE_INERT;
    if (retry) mode=GU_MODE_UNLOCK_ATTEMPT;
    if (mode==GU_MODE_COLD_ENTRY) {
        status=key ? WdfRegistryQueryULong(key,&budgetName,&budget) : STATUS_DEVICE_NOT_READY;
        (void)GuStartupEvent(GU_ST_BUDGET_READ,status,budget,0,0,0);
        if (status==STATUS_SUCCESS) {
            status=WdfRegistryQueryULong(key,&loName,&lo);
            (void)GuStartupEvent(GU_ST_TRIAL_LO_READ,status,lo,0,0,0);
        }
        if (status==STATUS_SUCCESS) {
            status=WdfRegistryQueryULong(key,&hiName,&hi);
            (void)GuStartupEvent(GU_ST_TRIAL_HI_READ,status,hi,0,0,0);
        }
        GuTrace.TrialLo=lo;GuTrace.TrialHi=hi;GuTrace.BudgetBefore=budget;GuTrace.Remaining=budget;
        if (trace!=STATUS_SUCCESS) (void)GuStartupEvent(GU_ST_SKIP,trace,mode,budget,0,0);
        if (trace!=STATUS_SUCCESS || status!=STATUS_SUCCESS || !budget || budget>2 || !(lo|hi)) mode=GU_MODE_INERT;
        else {
            GuColdLoad.TrialLo=lo;GuColdLoad.TrialHi=hi;
            GuColdLoad.Index=3-budget;GuColdLoad.Remaining=budget;
            GuTrace.Index=GuColdLoad.Index;
        }
    }
    if (mode==GU_MODE_UNLOCK_ATTEMPT) {
        DECLARE_CONST_UNICODE_STRING(idLoName,L"AttemptLo");
        DECLARE_CONST_UNICODE_STRING(idHiName,L"AttemptHi");
        DECLARE_CONST_UNICODE_STRING(armLoName,L"ArmLo");
        DECLARE_CONST_UNICODE_STRING(armHiName,L"ArmHi");
        u64 now=0,boot=0,arm;
        /* Latch the identity and arming time once, at this load. A later edit
         * of any of them no longer describes this attempt. */
        status=key ? WdfRegistryQueryULong(key,&idLoName,&GuAttempt.IdLo) : STATUS_DEVICE_NOT_READY;
        (void)GuStartupEvent(GU_ST_ATTEMPT_ID,status,GuAttempt.IdLo,0,0,0);
        if (status==STATUS_SUCCESS) {
            status=WdfRegistryQueryULong(key,&idHiName,&GuAttempt.IdHi);
            (void)GuStartupEvent(GU_ST_ATTEMPT_ID,status,GuAttempt.IdHi,0,0,0);
        }
        if (status==STATUS_SUCCESS) {
            status=WdfRegistryQueryULong(key,&armLoName,&GuAttempt.ArmLo);
            (void)GuStartupEvent(GU_ST_ATTEMPT_ARM,status,GuAttempt.ArmLo,0,0,0);
        }
        if (status==STATUS_SUCCESS) {
            status=WdfRegistryQueryULong(key,&armHiName,&GuAttempt.ArmHi);
            (void)GuStartupEvent(GU_ST_ATTEMPT_ARM,status,GuAttempt.ArmHi,0,0,0);
        }
        if (status==STATUS_SUCCESS && !(GuAttempt.IdLo|GuAttempt.IdHi)) status=STATUS_INVALID_DEVICE_STATE;
        if (status==STATUS_SUCCESS) {
            DECLARE_CONST_UNICODE_STRING(policyName,L"AttemptPolicy");
            /* Absent means the cautious choice: the engine runs only if the
             * token could be made durable. Anything but the two policies
             * selects nothing. */
            status=WdfRegistryQueryULong(key,&policyName,&GuAttempt.Policy);
            if (status==STATUS_OBJECT_NAME_NOT_FOUND) {
                GuAttempt.Policy=GU_UNLOCK_REQUIRE_DURABLE; status=STATUS_SUCCESS;
            }
            (void)GuStartupEvent(GU_ST_ATTEMPT_POLICY,status,GuAttempt.Policy,0,0,0);
            if (status==STATUS_SUCCESS && GuAttempt.Policy!=GU_UNLOCK_REQUIRE_DURABLE &&
                GuAttempt.Policy!=GU_UNLOCK_ACCEPT_UNDURABLE &&
                GuAttempt.Policy!=GU_UNLOCK_NEXT_BOOT &&
                GuAttempt.Policy!=GU_UNLOCK_BOOT_RETRY) status=STATUS_INVALID_DEVICE_STATE;
            if (status==STATUS_SUCCESS && GuAttempt.Policy==GU_UNLOCK_NEXT_BOOT) {
                DECLARE_CONST_UNICODE_STRING(autoName,L"AutoBootEnabled");
                ULONG enabled=0;
                status=WdfRegistryQueryULong(key,&autoName,&enabled);
                if (status==STATUS_SUCCESS && enabled!=1) status=STATUS_INVALID_DEVICE_STATE;
            }
        }
        if (status==STATUS_SUCCESS) {
            GuOsTimeIdentity(&now,&boot);
            arm=((u64)GuAttempt.ArmHi<<32)|GuAttempt.ArmLo;
            GuAttempt.AgeSeconds=GuOsAttemptAge(now,arm);
            #ifdef GU_UNLOCK_BUILD
            if(GuAttempt.Policy==GU_UNLOCK_BOOT_RETRY) {
                status=GuRetryAdmit(key,initial,GuAttempt.IdLo,GuAttempt.IdHi,GuAttempt.ArmLo,GuAttempt.ArmHi,now,boot);
                if(status==STATUS_SUCCESS) {
                    u64 id=GuRetryId(&GuRetry,GuRetry.Used+1);
                    GuAttempt.IdLo=(ULONG)id;GuAttempt.IdHi=(ULONG)(id>>32);
                }
            }
            #endif
            /* A missing arm, one from the future beyond clock-tolerance, or
             * one older than the freshness bound selects nothing. */
            if (!GuAttemptTimeValid(now,boot,arm,GuAttempt.Policy))
                status=STATUS_TIMEOUT;
            if (status==STATUS_SUCCESS && GuAttempt.Policy==GU_UNLOCK_NEXT_BOOT) {
                u64 shutdown=0;
                status=GuOsLastShutdown(&shutdown);
                /* Positive evidence after this ticket was armed is required.
                 * A stale/missing stamp cannot authorize another GPU attempt.
                 * This read does not flush a hive or open the marker file. */
                if (status==STATUS_SUCCESS && !(arm<shutdown && shutdown<=boot))
                    status=STATUS_INVALID_DEVICE_STATE;
                (void)GuStartupEvent(GU_ST_AUTO_SHUTDOWN,status,(ULONG)shutdown,
                    (ULONG)(shutdown>>32),GuAttempt.ArmLo,GuAttempt.ArmHi);
            }
        }
        (void)GuStartupEvent(GU_ST_ATTEMPT_ARM,status,GuAttempt.ArmLo,GuAttempt.ArmHi,GuAttempt.AgeSeconds,0);
        if (trace!=STATUS_SUCCESS) (void)GuStartupEvent(GU_ST_SKIP,trace,mode,0,0,0);
        if (trace!=STATUS_SUCCESS || status!=STATUS_SUCCESS) mode=GU_MODE_INERT;
        else GuAttempt.Latched=TRUE;
    }
    GuTrace.ModeSelected=mode;
    (void)GuStartupEvent(GU_ST_MODE_SELECTED,mode==GU_MODE_INERT ? STATUS_DEVICE_NOT_READY : STATUS_SUCCESS,mode,budget,0,0);
    trace=GuStartupCommitInternal(FALSE);
    if (mode==GU_MODE_COLD_ENTRY && trace!=STATUS_SUCCESS) {
        mode=GU_MODE_INERT;GuTrace.ModeSelected=mode;
        (void)GuStartupEvent(GU_ST_SKIP,trace,mode,budget,0,0);
    }
    if (key) WdfRegistryClose(key);
    /* Automatic arming uses the same mandatory cold-Fill persistence path as
     * manual attempts. DriverEntry performs read-only admission only: no token
     * flush or marker-file operation at the early two-second load point. */
    return mode;
}
/* The marker's text, fixed width and without a formatting library:
 * "gpuunlock consumed " then the attempt and the arm in hex. */
static void GuAttemptText(char *Text, const struct gu_attempt *a)
{
    static const char digits[]="0123456789abcdef";
    const ULONG words[4]={a->IdHi,a->IdLo,a->ArmHi,a->ArmLo};
    char *p=Text;
    unsigned i,j;
    /* The file stores GU_MARKER_BYTES, including the serialized padding. */
    RtlZeroMemory(Text,GU_MARKER_BYTES);
    RtlCopyMemory(p,"gpuunlock consumed ",19); p+=19;
    for (i=0;i<4;i++) for (j=8;j--;) *p++=digits[(words[i]>>(j*4))&0xfu];
    *p=0;
}
/* What the marker file says about this attempt. Read once, before the first
 * Fill; an attempt that already ran is refused when its token is consumed. */
void GuOsAttemptMarker(void)
{
    char text[GU_MARKER_BYTES],expected[GU_MARKER_BYTES];
    NTSTATUS status;
    if (!GuAttempt.Latched || GuAttempt.Marker!=GU_MARKER_UNCHECKED) return;
    /* Policy 4 uses the flushed registry journal, never marker-file I/O. */
    if(GuAttempt.Policy==GU_UNLOCK_BOOT_RETRY) { GuAttempt.Marker=GU_MARKER_RETRY_JOURNAL; return; }
    status=GuOsLeafMarkerRead(text);
    if (status==STATUS_OBJECT_NAME_NOT_FOUND) GuAttempt.Marker=GU_MARKER_ABSENT;
    else if (status==STATUS_SUCCESS) {
        GuAttemptText(expected,&GuAttempt);
        if (!memcmp(text,expected,GU_ATTEMPT_TEXT)) GuAttempt.Marker=GU_MARKER_OURS;
        else {
            RtlCopyMemory(expected+10,"prepared",8);
            GuAttempt.Marker=!memcmp(text,expected,GU_MARKER_BYTES) ? GU_MARKER_PREPARED : GU_MARKER_OTHER;
        }
    } else GuAttempt.Marker=GU_MARKER_UNREADABLE;
    /* The status field of this event is the marker state, not an NTSTATUS. */
    (void)GuStartupEvent(GU_ST_ATTEMPT_MARKER,(NTSTATUS)GuAttempt.Marker,0,0,0,0);
}

#ifdef GU_UNLOCK_BUILD
static NTSTATUS GuRetryConsume(WDFKEY key,ULONG mode,ULONG lo,ULONG hi,ULONG armlo,ULONG armhi,u64 now,u64 boot)
{
    DECLARE_CONST_UNICODE_STRING(name,L"BootRetryJournal");
    DECLARE_CONST_UNICODE_STRING(modeName,L"Mode");
    DECLARE_CONST_UNICODE_STRING(policyName,L"AttemptPolicy");
    DECLARE_CONST_UNICODE_STRING(enabledName,L"AutoBootEnabled");
    struct gu_retry_record current,next,check;
    ULONG policy=0,enabled=0;u64 id;NTSTATUS status;
    status=GuRetryRead(key,&current);
    if(status!=STATUS_SUCCESS) return status;
    if(memcmp(&current,&GuRetry,sizeof(current)) || current.Used>=GU_RETRY_MAX ||
       lo!=current.SessionLo || hi!=current.SessionHi || armlo!=current.ArmLo || armhi!=current.ArmHi ||
       (mode!=4 && !(mode==0 && current.Used)) ||
       !GuAttemptTimeValid(now,boot,GuRetryArm(&current),GU_UNLOCK_BOOT_RETRY) ||
       (current.Used && boot<=GuRetryBoot(&current)+50000000ull)) return STATUS_INVALID_DEVICE_STATE;
    status=WdfRegistryQueryULong(key,&policyName,&policy);
    if(status==STATUS_SUCCESS) status=WdfRegistryQueryULong(key,&enabledName,&enabled);
    if(status!=STATUS_SUCCESS || policy!=GU_UNLOCK_BOOT_RETRY || enabled!=1) return STATUS_INVALID_DEVICE_STATE;
    next=current;next.Used++;next.BootLo=(ULONG)boot;next.BootHi=(ULONG)(boot>>32);
    id=GuRetryId(&next,next.Used);next.AttemptLo=(ULONG)id;next.AttemptHi=(ULONG)(id>>32);
    if(!id || next.AttemptLo!=GuAttempt.IdLo || next.AttemptHi!=GuAttempt.IdHi) return STATUS_INVALID_DEVICE_STATE;
    next.Checksum=GuRetryChecksum(&next);
    (void)GuStartupEvent(GU_ST_RETRY_SPEND,STATUS_PENDING,next.Used,GU_RETRY_MAX-next.Used,next.AttemptLo,next.AttemptHi);
    status=WdfRegistryAssignValue(key,&name,REG_BINARY,sizeof(next),&next);
    if(status==STATUS_SUCCESS) status=GuRetryRead(key,&check);
    if(status==STATUS_SUCCESS && memcmp(&check,&next,sizeof(check))) status=STATUS_DATA_ERROR;
    (void)GuStartupEvent(GU_ST_CONSUME_STEP,status,1,0,0,0);
    if(status!=STATUS_SUCCESS) return status;
    status=WdfRegistryAssignULong(key,&modeName,GU_MODE_INERT);
    if(status==STATUS_SUCCESS) status=WdfRegistryQueryULong(key,&modeName,&GuAttempt.Readback);
    GuAttempt.ReadbackStatus=status;
    if(status==STATUS_SUCCESS && GuAttempt.Readback!=GU_MODE_INERT) status=STATUS_DATA_ERROR;
    (void)GuStartupEvent(GU_ST_CONSUME_STEP,status,2,GuAttempt.Readback,0,0);
    if(status!=STATUS_SUCCESS) return status;
    /* Budget, boot identity, attempt identity and Mode=0 must ALL be durable.
     * A marker-only token cannot make the retry counter durable, so no file
     * fallback and no AcceptReplayRisk exist for this policy. */
    (void)GuStartupEvent(GU_ST_CONSUME_STEP,STATUS_PENDING,3,0,0,0);
    GuAttempt.FlushStatus=ZwFlushKey(WdfRegistryWdmGetHandle(key));
    (void)GuStartupEvent(GU_ST_TOKEN_FLUSH,GuAttempt.FlushStatus,0,0,0,0);
    if(GuAttempt.FlushStatus!=STATUS_SUCCESS) { GuAttempt.Refusal=GU_REFUSAL_NOT_DURABLE;return GuAttempt.FlushStatus; }
    status=GuRetryRead(key,&check);
    if(status==STATUS_SUCCESS && memcmp(&check,&next,sizeof(check))) status=STATUS_DATA_ERROR;
    if(status==STATUS_SUCCESS) status=WdfRegistryQueryULong(key,&enabledName,&enabled);
    if(status==STATUS_SUCCESS && enabled!=1) status=STATUS_INVALID_DEVICE_STATE;
    if(status!=STATUS_SUCCESS) return status;
    GuAttempt.Durable=TRUE;GuRetry=next;
    (void)GuStartupEvent(GU_ST_RETRY_SPEND,STATUS_SUCCESS,next.Used,GU_RETRY_MAX-next.Used,next.AttemptLo,next.AttemptHi);
    return STATUS_SUCCESS;
}
#endif
NTSTATUS GuOsAttemptConsume(void)
{
    DECLARE_CONST_UNICODE_STRING(modeName,L"Mode");
    DECLARE_CONST_UNICODE_STRING(idLoName,L"AttemptLo");
    DECLARE_CONST_UNICODE_STRING(idHiName,L"AttemptHi");
    DECLARE_CONST_UNICODE_STRING(armLoName,L"ArmLo");
    DECLARE_CONST_UNICODE_STRING(armHiName,L"ArmHi");
    WDFKEY key=NULL;
    ULONG mode=~0u,lo=0,hi=0,armlo=0,armhi=0,age=0;
    char text[GU_MARKER_BYTES],check[GU_MARKER_BYTES];
    u64 now,boot;
    NTSTATUS status;
    if (GuAttempt.Consumed) return GuAttempt.ConsumeStatus;
    GuAttempt.Consumed=TRUE;GuAttempt.ConsumeStatus=STATUS_DEVICE_NOT_READY;
    GuAttempt.FlushStatus=GuAttempt.MarkerStatus=GuAttempt.LaterFlushStatus=STATUS_NOT_SUPPORTED;
    (void)GuStartupEvent(GU_ST_ATTEMPT_CONSUME,STATUS_PENDING,0,0,0,0);
    status=WdfDriverOpenParametersRegistryKey(GuColdDriver,KEY_QUERY_VALUE|KEY_SET_VALUE,WDF_NO_OBJECT_ATTRIBUTES,&key);
    if (status!=STATUS_SUCCESS) goto done;
#define GU_ATTEMPT_QUERY(name,value) do { \
    status=WdfRegistryQueryULong(key,&name,&value); \
    if (status!=STATUS_SUCCESS) goto done; \
} while (0)
    GU_ATTEMPT_QUERY(modeName,mode);
    GU_ATTEMPT_QUERY(idLoName,lo);
    GU_ATTEMPT_QUERY(idHiName,hi);
    GU_ATTEMPT_QUERY(armLoName,armlo);
    GU_ATTEMPT_QUERY(armHiName,armhi);
#undef GU_ATTEMPT_QUERY
    /* The arm must still be the one latched at entry, and still fresh. A
     * disarmed or re-armed token runs nothing. */
    GuOsTimeIdentity(&now,&boot);
    age=GuOsAttemptAge(now,((u64)armhi<<32)|armlo);
    #ifdef GU_UNLOCK_BUILD
    if(GuAttempt.Policy==GU_UNLOCK_BOOT_RETRY) {
        /* Both clock readings estimate the same boot. Journal the original
         * GSTP identity exactly, rather than a later sub-millisecond estimate. */
        if(boot>GuColdLoad.BootTime+50000000ull || GuColdLoad.BootTime>boot+50000000ull)
            status=STATUS_INVALID_DEVICE_STATE;
        else status=GuRetryConsume(key,mode,lo,hi,armlo,armhi,now,GuColdLoad.BootTime);
        goto done;
    }
    #endif
    if (mode!=GU_MODE_UNLOCK_ATTEMPT || lo!=GuAttempt.IdLo || hi!=GuAttempt.IdHi || !(lo|hi) ||
        armlo!=GuAttempt.ArmLo || armhi!=GuAttempt.ArmHi || !((u64)armhi<<32|armlo) ||
        !GuAttemptTimeValid(now,boot,((u64)armhi<<32)|armlo,GuAttempt.Policy)) { status=STATUS_INVALID_DEVICE_STATE; goto done; }
    /* The token: Mode=0 written and read back. If it cannot be written, the
     * attempt does not run. */
    status=WdfRegistryAssignULong(key,&modeName,GU_MODE_INERT);
    if (status!=STATUS_SUCCESS) goto done;
    GuAttempt.ReadbackStatus=WdfRegistryQueryULong(key,&modeName,&GuAttempt.Readback);
    status=GuAttempt.ReadbackStatus;
    if (status==STATUS_SUCCESS && GuAttempt.Readback!=GU_MODE_INERT) status=STATUS_DATA_ERROR;
    if (status!=STATUS_SUCCESS) goto done;
    GuOsAttemptMarker();
    /* An attempt that already ran is not repeated, whatever the registry
     * says: a crash can have lost its Mode=0. Mode=0 is written again above
     * and flushed here; the marker stays as it is. */
    if (GuAttempt.Marker==GU_MARKER_OURS) {
        GuAttempt.ReplayRefused=TRUE;
        status=STATUS_RETRY;
        GuAttempt.FlushStatus=ZwFlushKey(WdfRegistryWdmGetHandle(key));
        (void)GuStartupEvent(GU_ST_ATTEMPT_REPLAY,GuAttempt.FlushStatus,GuAttempt.Marker,0,0,0);
        goto done;
    }
    /* Durable, in this order: the hive; then, where the hive refuses as it
     * does early in boot, a marker file written through to the disk and read
     * back. Either one is enough for a later load to know this attempt ran. */
    GuAttempt.FlushStatus=ZwFlushKey(WdfRegistryWdmGetHandle(key));
    (void)GuStartupEvent(GU_ST_TOKEN_FLUSH,GuAttempt.FlushStatus,0,0,0,0);
    if (GuAttempt.FlushStatus==STATUS_SUCCESS)
        GuAttempt.Durable=TRUE;
    else {
        GuAttemptText(text,&GuAttempt);
        GuAttempt.MarkerStatus=GuOsLeafMarkerWrite(text);
        if (GuAttempt.MarkerStatus==STATUS_SUCCESS) {
            GuAttempt.MarkerStatus=GuOsLeafMarkerRead(check);
            if (GuAttempt.MarkerStatus==STATUS_SUCCESS && memcmp(check,text,GU_ATTEMPT_TEXT)!=0)
                GuAttempt.MarkerStatus=STATUS_DATA_ERROR;
        }
        (void)GuStartupEvent(GU_ST_ATTEMPT_MARKER,GuAttempt.MarkerStatus,0,0,0,0);
        GuAttempt.Durable=GuAttempt.MarkerStatus==STATUS_SUCCESS;
    }
    if (!GuAttempt.Durable || GuAttempt.Marker==GU_MARKER_UNREADABLE) {
        /* Without a durable token a crash repeats this attempt at the next
         * load. A marker that could not be read might already name this
         * attempt. Only an arm that said so runs on. */
        if (GuAttempt.Policy==GU_UNLOCK_ACCEPT_UNDURABLE) GuAttempt.UndurableAccepted=TRUE;
        else if (GuAttempt.Durable) {
            GuAttempt.Refusal=GU_REFUSAL_REPLAY_UNRULED;
            status=STATUS_DATA_ERROR;
        } else {
            GuAttempt.Refusal=GU_REFUSAL_NOT_DURABLE;
            status=STATUS_MEDIA_WRITE_PROTECTED;
        }
    }
done:
    if (key) WdfRegistryClose(key);
    GuAttempt.ConsumeStatus=status;
    (void)GuStartupEvent(GU_ST_ATTEMPT_CONSUME,status,mode,lo,age,GuAttempt.Readback);
    return status;
}

void GuOsAttemptFlushLater(void)
{
    WDFKEY key=NULL;
    NTSTATUS status;
    GuAttempt.LaterFlushStatus=STATUS_NOT_SUPPORTED;
    /* Only the token's flush is worth a second try, and only if it failed. */
    if (!GuAttempt.Consumed || GuAttempt.FlushStatus==STATUS_SUCCESS) return;
    status=WdfDriverOpenParametersRegistryKey(GuColdDriver,KEY_QUERY_VALUE|KEY_SET_VALUE,WDF_NO_OBJECT_ATTRIBUTES,&key);
    if (status==STATUS_SUCCESS) {
        GuAttempt.LaterFlushStatus=ZwFlushKey(WdfRegistryWdmGetHandle(key));
        WdfRegistryClose(key);
    } else
        GuAttempt.LaterFlushStatus=status;
    (void)GuStartupEvent(GU_ST_ATTEMPT_LATER_FLUSH,GuAttempt.LaterFlushStatus,0,0,0,0);
}

NTSTATUS GuOsColdConsume(void)
{
    DECLARE_CONST_UNICODE_STRING(modeName,L"Mode");
    DECLARE_CONST_UNICODE_STRING(budgetName,L"ColdLoadsRemaining");
    DECLARE_CONST_UNICODE_STRING(loName,L"ColdTrialLo");
    DECLARE_CONST_UNICODE_STRING(hiName,L"ColdTrialHi");
    WDFKEY key=NULL;
    ULONG mode=~0u,budget=0,lo=0,hi=0,remaining=~0u;
    NTSTATUS status;
    if (GuTokenAttempted) return GuTokenStatus;
    GuTokenAttempted=TRUE;
    status=GuStartupEvent(GU_ST_ELIGIBLE,STATUS_SUCCESS,GuColdLoad.Index,GuColdLoad.Remaining,0,0);
    if (status!=STATUS_SUCCESS) goto done;
    status=GuStartupCommit(); if (status!=STATUS_SUCCESS) goto done;
    status=WdfDriverOpenParametersRegistryKey(GuColdDriver,KEY_QUERY_VALUE|KEY_SET_VALUE,WDF_NO_OBJECT_ATTRIBUTES,&key);
    (void)GuStartupEvent(GU_ST_TOKEN_OPEN,status,0,0,0,0);
    if (status!=STATUS_SUCCESS) goto done;
#define GU_TOKEN_QUERY(name,value,event) do { \
    status=WdfRegistryQueryULong(key,&name,&value); \
    (void)GuStartupEvent(event,status,value,0,0,0); \
    if (status!=STATUS_SUCCESS) goto done; \
} while (0)
    GU_TOKEN_QUERY(modeName,mode,GU_ST_TOKEN_MODE);
    GU_TOKEN_QUERY(budgetName,budget,GU_ST_TOKEN_BUDGET);
    GU_TOKEN_QUERY(loName,lo,GU_ST_TOKEN_LO);
    GU_TOKEN_QUERY(hiName,hi,GU_ST_TOKEN_HI);
    if (mode!=GU_MODE_COLD_ENTRY || !budget || budget>2 || budget!=GuColdLoad.Remaining ||
        lo!=GuColdLoad.TrialLo || hi!=GuColdLoad.TrialHi || !(lo|hi)) { status=STATUS_INVALID_DEVICE_STATE; goto done; }
    status=WdfRegistryAssignULong(key,&budgetName,budget-1);
    (void)GuStartupEvent(GU_ST_BUDGET_WRITE,status,budget,budget-1,0,0);
    if (status!=STATUS_SUCCESS) goto done;
    if (budget==1) {
        status=WdfRegistryAssignULong(key,&modeName,GU_MODE_INERT);
        (void)GuStartupEvent(GU_ST_MODE_WRITE,status,GU_MODE_INERT,0,0,0);
        if (status!=STATUS_SUCCESS) goto done;
    }
    status=ZwFlushKey(WdfRegistryWdmGetHandle(key));
    (void)GuStartupEvent(GU_ST_TOKEN_FLUSH,status,0,0,0,0);if (status!=STATUS_SUCCESS) goto done;
    GU_TOKEN_QUERY(budgetName,remaining,GU_ST_BUDGET_VERIFY);
    GU_TOKEN_QUERY(modeName,mode,GU_ST_MODE_VERIFY);
    if (remaining!=budget-1 || mode!=(budget==1 ? GU_MODE_INERT : GU_MODE_COLD_ENTRY)) { status=STATUS_DATA_ERROR;goto done; }
    GuColdLoad.Remaining=remaining;GuColdLoad.Consumed=1;
    GuTrace.Remaining=remaining;GuTrace.Consumed=1;
done:
#undef GU_TOKEN_QUERY
    if (key) WdfRegistryClose(key);
    GuTokenStatus=status;
    if (GuStartupEvent(GU_ST_TOKEN_END,status,GuColdLoad.Index,GuColdLoad.Remaining,GuColdLoad.Consumed,0)!=STATUS_SUCCESS && status==STATUS_SUCCESS)
        GuTokenStatus=STATUS_DATA_ERROR;
    return GuTokenStatus;
}

NTSTATUS GuOsBusAcquire(WDFDEVICE Device, struct gu_os_bus **Bus)
{
	/* wdmguid.h GUID_BUS_INTERFACE_STANDARD, kept local so the image has no
	 * external GUID-definition dependency. */
	static const GUID bus_guid = {0x496b8280, 0x6f25, 0x11d0,
		{0xbe, 0xaf, 0x08, 0x00, 0x2b, 0xe2, 0x09, 0x2f}};
	struct gu_os_bus *bus;
	NTSTATUS status;
	*Bus = NULL;
	bus = (struct gu_os_bus *)GuOsAlloc(sizeof(*bus));
	if (!bus)
		return STATUS_INSUFFICIENT_RESOURCES;
	status = WdfFdoQueryForInterface(Device, &bus_guid, (PINTERFACE)&bus->interface,
					 (USHORT)sizeof(bus->interface),
					 GU_BUS_INTERFACE_VERSION, NULL);
	if (!NT_SUCCESS(status)) {
		GuOsFree(bus);
		return status;
	}
	if (bus->interface.Size < FIELD_OFFSET(BUS_INTERFACE_STANDARD, GetBusData) + sizeof(PGET_SET_DEVICE_DATA) ||
	    !bus->interface.GetBusData || !bus->interface.InterfaceDereference) {
		if (bus->interface.InterfaceDereference)
			bus->interface.InterfaceDereference(bus->interface.Context);
		GuOsFree(bus);
		return STATUS_NOT_SUPPORTED;
	}
	*Bus = bus;
	return STATUS_SUCCESS;
}
void GuOsBusRelease(struct gu_os_bus *Bus)
{
	if (!Bus)
		return;
	Bus->interface.InterfaceDereference(Bus->interface.Context);
	GuOsFree(Bus);
}
u32 GuOsConfigRead(struct gu_os_bus *Bus, u32 Offset, void *Buffer, u32 Length)
{
	if (!Bus || !Buffer || !Length || Offset > 0x100u || Length > 0x100u - Offset)
		return 0;
	return GuOsLeafConfigRead(Bus, Offset, Buffer, Length);
}

NTSTATUS GuOsBar0Map(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated,
		     u32 Bar0Config, struct gu_os_bar0 **Bar0, void **Virtual,
		     size_t *Length)
{
	PCM_PARTIAL_RESOURCE_DESCRIPTOR raw, translated;
	ULONG count, i, found = ULONG_MAX;
	ULONGLONG bytes;
	NTSTATUS status;
	UNREFERENCED_PARAMETER(Device);
	*Bar0 = NULL;
	*Virtual = NULL;
	*Length = 0;
	/* A 32-bit memory BAR only: a 64-bit one would need both halves matched. */
	if (!Raw || !Translated || (Bar0Config & 0x7u))
		return STATUS_NOT_SUPPORTED;
	count = WdfCmResourceListGetCount(Raw);
	if (count != WdfCmResourceListGetCount(Translated))
		return STATUS_DEVICE_CONFIGURATION_ERROR;
	/* The raw list carries bus addresses: BAR0 is the one this device answers. */
	for (i = 0; i < count; i++) {
		raw = WdfCmResourceListGetDescriptor(Raw, i);
		if (raw->Type == CmResourceTypeMemory &&
		    raw->u.Memory.Start.QuadPart == (LONGLONG)(Bar0Config & ~0xFu)) {
			found = i;
			break;
		}
	}
	if (found == ULONG_MAX)
		return STATUS_DEVICE_CONFIGURATION_ERROR;
	translated = WdfCmResourceListGetDescriptor(Translated, found);
	bytes = translated->u.Memory.Length;
	if (translated->Type != CmResourceTypeMemory || bytes < GU_BAR0_MIN || bytes > GU_BAR0_MAX)
		return STATUS_DEVICE_CONFIGURATION_ERROR;
	status = GuOsLeafBar0Map(translated->u.Memory.Start, (size_t)bytes, Bar0, Virtual);
	if (NT_SUCCESS(status))
		*Length = (size_t)bytes;
	return status;
}

void GuOsBar0Unmap(struct gu_os_bar0 *Bar0)
{
	if (Bar0)
		GuOsLeafBar0Unmap(Bar0);
}

NTSTATUS GuOsAssetsLoad(WDFDEVICE Device, struct gu_os_assets **Assets)
{
	struct gu_os_assets *assets;
	NTSTATUS status = STATUS_SUCCESS;
	ULONG i, j;
	UNREFERENCED_PARAMETER(Device);
	*Assets = NULL;
	assets = (struct gu_os_assets *)GuOsAlloc(sizeof(*assets));
	if (!assets)
		return STATUS_INSUFFICIENT_RESOURCES;
	for (i = 0; i < GU_OS_ASSET_COUNT && NT_SUCCESS(status); i++) {
		status = GuOsLeafAssetLoad(i, &assets->data[i], &assets->size[i]);
		if (!NT_SUCCESS(status) || !assets->data[i] || !assets->size[i] ||
		    assets->size[i] > GU_OS_ASSET_MAX) {
			for (j = 0; j <= i; j++)
				GuOsFree(assets->data[j]);
			GuOsFree(assets);
			return NT_SUCCESS(status) ? STATUS_FILE_TOO_LARGE : status;
		}
	}
	*Assets = assets;
	return STATUS_SUCCESS;
}
void GuOsAssetsRelease(struct gu_os_assets *Assets)
{
	ULONG i;
	if (!Assets)
		return;
	for (i = 0; i < GU_OS_ASSET_COUNT; i++)
		GuOsFree(Assets->data[i]);
	GuOsFree(Assets);
}
int GuOsAssetFind(const struct gu_os_assets *Assets, const char *Name, const u8 **Data, size_t *Size)
{
	const char *base = Name;
	ULONG i;
	if (!Assets || !Name)
		return -ENOENT;
	while (*base)
		base++;
	while (base > Name && base[-1] != '/' && base[-1] != '\\')
		base--;
	for (i = 0; i < GU_OS_ASSET_COUNT; i++) {
		const char *a = GuOsAssetNames[i];
		const char *b = base;
		while (*a && *a == *b) {
			a++;
			b++;
		}
		if (!*a && !*b) {
			*Data = Assets->data[i];
			*Size = Assets->size[i];
			return (int)i;
		}
	}
	return -ENOENT;
}

static int GuOsIsConversion(char c)
{
	static const char list[] = "diouxXeEfgGcsp";
	size_t i;
	for (i = 0; i < sizeof(list) - 1; i++)
		if (list[i] == c)
			return 1;
	return 0;
}
size_t GuOsNormalizeFormat(char *Out, size_t Bytes, const char *Format)
{
	size_t out = 0;
	const char *in = Format;
	if (!Out || Bytes < 2) {
		if (Out && Bytes)
			Out[0] = 0;
		return 0;
	}
	Out[0] = 0;
	if (!Format)
		return 0;
	/* The OS formatter has no z or ll size modifiers: size_t is I, long long
	 * is I64. Everything else passes through untouched. A format that does
	 * not fit whole produces nothing: a cut conversion is never handed on. */
	while (*in) {
		if (out + 2 >= Bytes)
			goto overflow;			/* one character and the terminator */
		if (*in != '%') {
			Out[out++] = *in++;
			continue;
		}
		Out[out++] = *in++;
		if (*in == '%') {
			if (out + 2 >= Bytes)
				goto overflow;
			Out[out++] = *in++;
			continue;
		}
		for (;;) {
			if (out + 4 >= Bytes)
				goto overflow;		/* a rewritten modifier needs three */
			if (*in == 'l' && in[1] == 'l') {
				Out[out++] = 'I';
				Out[out++] = '6';
				Out[out++] = '4';
				in += 2;
				continue;
			}
			if (*in == 'z') {
				Out[out++] = 'I';
				in++;
				continue;
			}
			Out[out++] = *in;
			if (!*in || GuOsIsConversion(*in))
				break;
			in++;
		}
		if (*in)
			in++;
	}
	Out[out] = 0;
	return out;
overflow:
	Out[0] = 0;
	return 0;
}
size_t GuOsFormat(char *Buffer, size_t Bytes, const char *Format, va_list Args)
{
	char normalized[512];
	if (!Buffer || Bytes < 2)
		return 0;
	Buffer[0] = 0;
	if (!GuOsNormalizeFormat(normalized, sizeof(normalized), Format))
		return 0;
	GuOsLeafFormat(Buffer, Bytes, normalized, Args);
	return GuOsTextLength(Buffer, Bytes);
}

NTSTATUS GuOsStatusWrite(WDFDEVICE Device, const struct gu_txn_status *Status)
{
	DECLARE_CONST_UNICODE_STRING(logName, L"Log");
	DECLARE_CONST_UNICODE_STRING(coldName, L"ColdRecord");
	DECLARE_CONST_UNICODE_STRING(trial1Name, L"Trial1");
	DECLARE_CONST_UNICODE_STRING(trial2Name, L"Trial2");
	static const PCWSTR names[] = {
		L"Version", L"Mode", L"Stage", L"Verify", L"EngineResult", L"EntryReset",
		L"PrepareStatus", L"Resets", L"ResetFailures", L"Entry", L"Exposed",
		L"Cancelled", L"Aborted", L"Unlocked", L"ConfigWrites", L"ChipId", L"Command",
		L"EntryResetAttempted", L"PublicationBlocked",
	};
	static const size_t offsets[] = {
		FIELD_OFFSET(struct gu_txn_status, Version),
		FIELD_OFFSET(struct gu_txn_status, Mode),
		FIELD_OFFSET(struct gu_txn_status, Stage),
		FIELD_OFFSET(struct gu_txn_status, Verify),
		FIELD_OFFSET(struct gu_txn_status, EngineResult),
		FIELD_OFFSET(struct gu_txn_status, EntryReset),
		FIELD_OFFSET(struct gu_txn_status, PrepareStatus),
		FIELD_OFFSET(struct gu_txn_status, Resets),
		FIELD_OFFSET(struct gu_txn_status, ResetFailures),
		FIELD_OFFSET(struct gu_txn_status, Entry),
		FIELD_OFFSET(struct gu_txn_status, Exposed),
		FIELD_OFFSET(struct gu_txn_status, Cancelled),
		FIELD_OFFSET(struct gu_txn_status, Aborted),
		FIELD_OFFSET(struct gu_txn_status, Unlocked),
		FIELD_OFFSET(struct gu_txn_status, ConfigWrites),
		FIELD_OFFSET(struct gu_txn_status, ChipId),
		FIELD_OFFSET(struct gu_txn_status, Command),
		FIELD_OFFSET(struct gu_txn_status, EntryResetAttempted),
		FIELD_OFFSET(struct gu_txn_status, PublicationBlocked),
	};
	UNICODE_STRING name;
	WDFKEY key = NULL;
	NTSTATUS status;
	size_t i, length;
	status = GuOsDeviceSubkey(Device, L"GpuUnlockStatus", &key);
	if (!NT_SUCCESS(status))
		return status;
	for (i = 0; i < RTL_NUMBER_OF(names); i++) {
		RtlInitUnicodeString(&name, names[i]);
		/* Each write is independent; a missing value reads back as 0. */
		(void)WdfRegistryAssignULong(key, &name, *(const ULONG *)((const char *)Status + offsets[i]));
	}
	length = GuOsTextLength(Status->Log, sizeof(Status->Log));
	(void)WdfRegistryAssignValue(key, &logName, REG_BINARY, (ULONG)(length + 1),
					      (PVOID)(uintptr_t)Status->Log);
	status = STATUS_SUCCESS;
	if (Status->Mode == GU_MODE_COLD_ENTRY) {
		const struct gu_cold_load *load = GuOsColdLoad();
		struct gu_cold_trial trial;
		RtlZeroMemory(&trial, sizeof(trial));
		trial.Magic = GU_COLD_TRIAL_MAGIC; trial.Version = 1; trial.Bytes = sizeof(trial);
		trial.TrialLo = load->TrialLo; trial.TrialHi = load->TrialHi;
		trial.Index = load->Index; trial.Remaining = load->Remaining;
		trial.LoadTimeLo = (ULONG)load->SystemTime; trial.LoadTimeHi = (ULONG)(load->SystemTime >> 32);
		trial.BootTimeLo = (ULONG)load->BootTime; trial.BootTimeHi = (ULONG)(load->BootTime >> 32);
		trial.Stage = Status->Cold.Flags & GU_COLD_FINISHED ?
			(Status->Cold.Result == GU_COLD_READY ? GU_TXN_COLD_COMPLETE : GU_TXN_COLD_BLOCKED) : Status->Stage;
		trial.EntryResetAttempted = Status->EntryResetAttempted;
		trial.Resets = Status->Resets; trial.Exposed = Status->Exposed; trial.PublicationBlocked = Status->PublicationBlocked;
		trial.Cold = Status->Cold;
		if (load->Consumed && (!load->Index || load->Index > 2)) { WdfRegistryClose(key); return STATUS_INVALID_DEVICE_STATE; }
		/* Journal the indexed envelope before MSE; flush it so a later
		 * boot cannot erase the first attempt's durable evidence. */
		if (load->Consumed) {
			status = WdfRegistryAssignValue(key, load->Index == 1 ? &trial1Name : &trial2Name,
				REG_BINARY, sizeof(trial), &trial);
			if (status == STATUS_SUCCESS) status = ZwFlushKey(WdfRegistryWdmGetHandle(key));
			if (status != STATUS_SUCCESS) { WdfRegistryClose(key); return status; }
		}
		status = WdfRegistryAssignValue(key, &coldName, REG_BINARY, sizeof(Status->Cold),
			(PVOID)(uintptr_t)&Status->Cold);
		if (status == STATUS_SUCCESS && (Status->Cold.Flags & GU_COLD_FINISHED))
			status = ZwFlushKey(WdfRegistryWdmGetHandle(key));
	} else if (Status->Mode == GU_MODE_UNLOCK_ATTEMPT) {
		/* Same cold envelope. Mode 4 flushes nothing but its own token. */
		status = WdfRegistryAssignValue(key, &coldName, REG_BINARY, sizeof(Status->Cold),
			(PVOID)(uintptr_t)&Status->Cold);
	}
	WdfRegistryClose(key);
	return status;
}

u32 GuOsConfigSpace(struct gu_os_bus *Bus, u32 Offset, void *Buffer, u32 Length)
{
	if (!Bus || !Buffer || !Length || (Offset & 3) || Offset > 0x1000u || Length > 0x1000u - Offset)
		return 0;
	return GuOsLeafConfigRead(Bus, Offset, Buffer, Length);
}
NTSTATUS GuOsUnlockWrite(WDFDEVICE Device, const struct gu_unlock_status *Status)
{
	DECLARE_CONST_UNICODE_STRING(name, L"UnlockRecord");
	WDFKEY key = NULL;
	NTSTATUS status;
	if (!Device || !Status)
		return STATUS_INVALID_PARAMETER;
	status = GuOsDeviceSubkey(Device, L"GpuUnlockStatus", &key);
	if (!NT_SUCCESS(status))
		return status;
	status = WdfRegistryAssignValue(key, &name, REG_BINARY, sizeof(*Status), (PVOID)Status);
	WdfRegistryClose(key);
	return status;
}
NTSTATUS GuOsQueueWork(WDFDEVICE Device, EVT_WDF_WORKITEM *Func)
{
	WDF_WORKITEM_CONFIG config;
	WDF_OBJECT_ATTRIBUTES attributes;
	WDFWORKITEM item = NULL;
	NTSTATUS status;
	if (!Device || !Func)
		return STATUS_INVALID_PARAMETER;
	/* The parent keeps the device context alive; it does not serialize this
	 * callback with PnP/power callbacks. This device inherits synchronization
	 * scope None. Work must not borrow prepare/release-owned allocations. */
	WDF_WORKITEM_CONFIG_INIT(&config, Func);
	config.AutomaticSerialization = FALSE;
	WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
	attributes.ParentObject = Device;
	status = WdfWorkItemCreate(&config, &attributes, &item);
	if (NT_SUCCESS(status))
		WdfWorkItemEnqueue(item);
	return status;
}
