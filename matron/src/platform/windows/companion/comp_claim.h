/*
 * comp_claim.h (plugin stage P2b): the claim on a real grid or arc, system-wide, for comp_real.h (creal_registry).
 * A claim is a named Windows object, "Local\VerdandiDevice-<key>", a small file mapping that holds who made it (instance number, process id). Creating it is atomic: the first claimant gets it, the next one finds it
 * already there and reads who holds it. The kernel closes the object when its process ends, however it ends (a crash, a kill), so a claim never outlives its instance. The standalone does not know these objects
 * (it is unchanged): it and an instance are kept apart by the port itself (a COM port opens exclusively), each program says so in its own words.
 */
#ifndef VERDANDI_COMP_CLAIM_H
#define VERDANDI_COMP_CLAIM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* who I am for the record in the claim object: the instance number (1, 2, ...) and the process id */
void ccl_init(unsigned instance, unsigned pid);
/* same contract as creal_registry: claim 0 = mine now, 1 = another holds it (holder: "instance 2 (process 4711)"), 2 = trouble (holder: why) */
int ccl_claim(void *user, const char *key, char *holder, size_t holder_n);
int ccl_peek(void *user, const char *key, char *holder, size_t holder_n);
void ccl_release(void *user, const char *key);

#ifdef __cplusplus
}
#endif
#endif
