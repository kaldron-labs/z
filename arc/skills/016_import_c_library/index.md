# Import a C library into Z

The [import-c-library skill](../../../skills/import-c-library/SKILL.md)
generalizes the nine stages in the OpenPGM goal and plan from
`arc/zmq/004_zmq_pgm`. The drafting conversation emphasized verification
at every handoff and a complete comparison of each Z layer with the
remaining port. The skill includes a worked example of how to map peer
lookup and iteration to separate intrusive memberships.

[Zquic's goal](../../zquic/000_quic_transport/goal.md) limited zngtcp2 to
reference use. Its [allocation review](../../zquic/001_http3_integration/quic_review.md)
and [recovery plan](../../zquic/004_recovery_state/plan.md) illustrate how
to account for copies and choose containers by the lifetime of their data.
