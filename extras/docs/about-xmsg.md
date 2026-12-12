# About XMSG

Background for the README: what a terminal session looks like on the wire, and where XMSG came from.

## A terminal session

A terminal session (what SINTRAN's CONNECT-TO does, and what the library's TAD asker does) runs
this ladder. Each data frame is also answered with an XMSG acknowledgement, not drawn:

```mermaid
sequenceDiagram
    participant A as libxmsg TAD asker
    participant T as *TADADM on the SINTRAN machine
    participant S as The session port
    A->>T: letter to port 0: "*TADADM" on system Dnnn
    T->>A: accept (from the *TADADM port)
    A->>T: session setup
    T->>A: port assignment: the session port
    S->>A: DUMM
    A->>S: terminal setup, then ESCA
    S->>A: ESRS, and RESE (each answered with RECO)
    S->>A: banner, prompt, RFI: the user may type
    loop while the user works
        A->>S: typed text (BDAT)
        S->>A: the host's text
    end
    A->>S: DCON: hang up
```

## Where XMSG came from

XMSG was built for direct links between machines: an HDLC line, or Norsk Data's Megalink
interface. The link layer on those lines is XLAP, the "Mini LAPB" this library speaks. For years
that was all there was. Norsk Data's Ethernet hardware and software came later, in the
early-to-mid 1980s. The exact year is not dated in any manual we hold: 1983 or 1984 is a guess.
Until then, a SINTRAN machine talked to another SINTRAN machine over an HDLC line, or not at all.

Megalink (ND 734) uses the same HDLC frame format as the ordinary HDLC DMA card (ND 730), but adds
a busy line for flow control. That lets it reach about 983 kbit/s full duplex between two Megalink
cards, against 307 kbit/s for the plain HDLC DMA card. The older HDLC card, driven by the CPU
instead of DMA, topped out at 19.2 kbit/s. All of these are point-to-point links. Leased and public
lines between sites were far slower, from 9.6 up to about 64 kbit/s.

When other networks did come, XMSG did not change. The COSMOS Programmer Guide says XMSG "allows
one to replace an HDLC/Megalink with any other network that offers the same facilities". It does
that with a network server: a program that takes the frames XMSG would have sent over the line and
carries them over another network. There were three of them:

- **X.25**, for wide-area networks, part of the COSMOS X.25 Option. Its Operator Guide is dated
  January 1984, and it replaces an older X.25 guide that we do not have. So X.25 came earlier, but
  we cannot say when.
- **X.21**, also for wide-area networks. Its Operator Guide is dated June 1984.
- **Ethernet**, for a local network.

So the HDLC line is not a side road. It is the way XMSG worked first, and for some years the only
way it worked. A device that speaks XMSG over HDLC, as this library does, joins the network
the way the machines themselves first did.

[Back to the repository README](../../README.md)
