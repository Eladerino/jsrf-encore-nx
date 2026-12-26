/* apu_trap_order.h -- whether a guest method waits for the front end's trap.
 *
 * DirectSound keeps its own copy of each voice list (the clients on
 * m_alstActiveVoices) and changes it the moment it writes the methods that
 * change the processor's lists: ActivateVoice writes SET_ANTECEDENT_VOICE
 * and VOICE_ON, then puts the client into its copy. Its idle-voice handler
 * (CMcpxVoiceClient::RemoveIdleVoice, 0x001A2E2E, run from the trap) then
 * unlinks a voice from the processor's list by that copy alone: it links
 * the copy's previous client to the copy's next one and makes the voice
 * point at itself. So the copy and the processor's list have to agree by
 * the time the handler runs.
 *
 * Holding guest methods while the trap stood broke that: a VOICE_ON written
 * during the trap waited in the queue while the handler ran on a copy that
 * already held its client. With the idle voice at the top of the list, the
 * handler took the new client for its predecessor, wrote that client's link
 * instead of the list's top, and left the top pointing at a voice that
 * points at itself. The queued VOICE_ON then put its voice in front of that,
 * and the list read "10, 5, 5, 5...": every voice behind 5 left the
 * processor's walk, was never reported idle, and DirectSound's
 * WaitForVoiceOff (0x001A308E, inlined in ActivateVoice 0x001A3E58) spun on
 * one of them for ever with its critical section held. The Garage freezes
 * of 0.2.37 and 0.7.0 (Sheet rows 1292, 1308, 1318).
 *
 * So a method runs when it arrives, trap or not, as DirectSound's order
 * assumes. The trapped method's FEDECMETH and FEDECPARAM, the reason the
 * queue was added, stay safe: fe_method does not publish them while the
 * front end is trapped. A method still waits behind methods already held,
 * so that arrival order never changes. RECOMP_APU_QUEUE_TRAPPED=1: hold
 * them through a trap, as before. No game here: src/apu/apu_vp.c asks, and
 * tests/apu_trap_order drives it.
 */
#ifndef APU_TRAP_ORDER_H
#define APU_TRAP_ORDER_H

/* 1 if a guest method arriving now is held in the queue. */
static inline int apu_method_waits(int trapped, unsigned held, int queue_trapped)
{
    if (held) return 1;             /* behind what is already held, in order */
    return trapped && queue_trapped;
}

#endif
