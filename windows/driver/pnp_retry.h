/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Added 2026-11-28: five-attempt journal; no GPU access or OS operation here. */
#ifndef GU_PNP_RETRY_H
#define GU_PNP_RETRY_H
#define GU_RETRY_MAGIC 0x35525547u /* GUR5 */
#define GU_RETRY_MAX 5u
struct gu_retry_record {
    ULONG Magic, Version, Bytes, Max;
    ULONG SessionLo, SessionHi, ArmLo, ArmHi;
    ULONG Used, BootLo, BootHi, AttemptLo, AttemptHi;
    ULONG Reserved0, Reserved1, Checksum;
};
_Static_assert(sizeof(struct gu_retry_record)==64,"GUR5 journal ABI");
static inline ULONG GuRetryChecksum(const struct gu_retry_record *r)
{
    const ULONG *words=(const ULONG *)r; ULONG i,sum=0x47555235u;
    for(i=0;i<15;i++) { sum=(sum<<5)|(sum>>27); sum^=words[i]; }
    return sum;
}
static inline u64 GuRetrySession(const struct gu_retry_record *r)
{ return ((u64)r->SessionHi<<32)|r->SessionLo; }
static inline u64 GuRetryArm(const struct gu_retry_record *r)
{ return ((u64)r->ArmHi<<32)|r->ArmLo; }
static inline u64 GuRetryBoot(const struct gu_retry_record *r)
{ return ((u64)r->BootHi<<32)|r->BootLo; }
static inline u64 GuRetryId(const struct gu_retry_record *r,ULONG index)
{ return GuRetrySession(r)^(u64)index; }
static inline BOOLEAN GuRetryValid(const struct gu_retry_record *r)
{
    u64 id=((u64)r->AttemptHi<<32)|r->AttemptLo;
    if(r->Magic!=GU_RETRY_MAGIC || r->Version!=1 || r->Bytes!=sizeof(*r) ||
       r->Max!=GU_RETRY_MAX || r->Used>GU_RETRY_MAX || !GuRetrySession(r) ||
       !GuRetryArm(r) || r->Reserved0 || r->Reserved1 || r->Checksum!=GuRetryChecksum(r)) return FALSE;
    if(!r->Used) return !GuRetryBoot(r) && !id;
    return GuRetryBoot(r)>GuRetryArm(r) && id && id==GuRetryId(r,r->Used);
}
#endif
