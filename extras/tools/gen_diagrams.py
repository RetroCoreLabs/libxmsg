#!/usr/bin/env python3
"""Draw the libxmsg architecture pictures as SVG, from one description each.

    python3 extras/tools/gen_diagrams.py            write extras/assets/<name>.svg
    python3 extras/tools/gen_diagrams.py --check    fail when a written file differs from what
                                                    the descriptions below would write now

Two forms of every picture:
  - the FILE (extras/assets/<name>.svg): for github.com and the READMEs. The text and lines
    follow the reader's light or dark setting through a prefers-color-scheme block.
  - the INLINE form (render(name, inline=True)): gen_docs.py puts it in the page, where the
    site's own light/dark switch decides the colours (extras/docs-site/extra.css sets the
    --lx-* variables on .lx-diagram). No prefers-color-scheme block there, or a reader who
    picks light on a dark system would get dark text on a light page.

Colours: the RetroCore Labs Mermaid palette (repo-standards standards/MERMAID_COLOR_STANDARDS.md),
saturated fills with white text, amber with black text. They read the same on a light and a dark
page, so only the lines, the notes and the card bodies change with the theme.

Every label is measured against its box and the script stops when one does not fit, so a
picture never ships with text running out of its box.
"""
import os
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
OUT = os.path.join(ROOT, 'extras', 'assets')

# kind -> (fill, stroke, text). Meaning follows the standard's table.
KINDS = {
    'app':   ('#2196F3', '#1565C0', '#ffffff'),   # a program a person drives or writes
    'core':  ('#009688', '#00695C', '#ffffff'),   # a protocol library
    'frame': ('#FFA726', '#F57C00', '#000000'),   # framing, buffers
    'tr':    ('#3F51B5', '#283593', '#ffffff'),   # a transport (TCP)
    'media': ('#9C27B0', '#7B1FA2', '#ffffff'),   # a physical line
    'ext':   ('#E91E63', '#AD1457', '#ffffff'),   # somebody else's machine
    'ok':    ('#4CAF50', '#2E7D32', '#ffffff'),
    'err':   ('#F44336', '#C62828', '#ffffff'),
}

FONT = 'system-ui, "Segoe UI", Roboto, Arial, sans-serif'
CHAR_W = 0.56       # average character width, in em, of the regular face
CHAR_W_BOLD = 0.62  # and of the bold one


def esc(s):
    return s.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')


def text_width(s, size, bold=False):
    return len(s) * size * (CHAR_W_BOLD if bold else CHAR_W)


class Diagram:
    def __init__(self, name, width, height, title, description):
        self.name = name
        self.w = width
        self.h = height
        self.title = title
        self.description = description
        self.parts = []
        self.boxes = {}

    # ---- fitting -------------------------------------------------------------------------
    def _fit(self, s, size, avail, bold, what):
        need = text_width(s, size, bold)
        if need > avail:
            raise SystemExit('%s: "%s" needs %.0f px and has %.0f (%s)' %
                             (self.name, s, need, avail, what))

    # ---- shapes --------------------------------------------------------------------------
    def box(self, key, x, y, w, h, title, lines=(), kind='core'):
        """A filled box: a bold title and up to a few small lines."""
        fill, stroke, ink = KINDS[kind]
        self.boxes[key] = (x, y, w, h)
        self._fit(title, 15, w - 16, True, 'title of ' + key)
        p = ['<rect x="%g" y="%g" width="%g" height="%g" rx="8" fill="%s" stroke="%s" '
             'stroke-width="2"/>' % (x, y, w, h, fill, stroke)]
        n = len(lines)
        block = 15 + 17 * n
        top = y + (h - block) / 2 + 13
        p.append('<text x="%g" y="%g" text-anchor="middle" font-size="15" font-weight="700" '
                 'fill="%s">%s</text>' % (x + w / 2, top, ink, esc(title)))
        for i, ln in enumerate(lines):
            self._fit(ln, 12.5, w - 16, False, 'line of ' + key)
            p.append('<text x="%g" y="%g" text-anchor="middle" font-size="12.5" fill="%s">%s'
                     '</text>' % (x + w / 2, top + 19 + 17 * i, ink, esc(ln)))
        self.parts.append(''.join(p))

    def card(self, key, x, y, w, h, title, tagline, kind, chips):
        """A library card: a coloured header band, a body that follows the theme, and chips.

        chips: list of rows; a row is a list of (label, sub) or (label, sub, width_share).
        """
        fill, stroke, ink = KINDS[kind]
        self.boxes[key] = (x, y, w, h)
        band = 46
        self._fit(title, 16, w - 20, True, 'title of ' + key)
        self._fit(tagline, 12.5, w - 20, False, 'tagline of ' + key)
        p = ['<rect x="%g" y="%g" width="%g" height="%g" rx="10" class="lx-card" '
             'stroke="%s" stroke-width="2"/>' % (x, y, w, h, fill),
             '<path d="M%g %g h%g a10 10 0 0 1 10 10 v%g h-%g v-%g a10 10 0 0 1 10 -10z" '
             'fill="%s"/>' % (x, y + 10 + 0, 0, 0, 0, 0, fill)]
        # The header band, drawn as a rounded-top rectangle.
        p[1] = ('<path d="M%g %g a10 10 0 0 1 10 -10 h%g a10 10 0 0 1 10 10 v%g h-%g z" '
                'fill="%s"/>' % (x, y + 10, w - 20, band - 10, w, fill))
        p.append('<text x="%g" y="%g" font-size="16" font-weight="700" fill="%s">%s</text>' %
                 (x + 14, y + 20, ink, esc(title)))
        p.append('<text x="%g" y="%g" font-size="12.5" fill="%s">%s</text>' %
                 (x + 14, y + 38, ink, esc(tagline)))
        row_h = 50
        gap = 10
        cy = y + band + 12
        for row in chips:
            shares = [c[2] if len(c) > 2 else 1 for c in row]
            total = sum(shares)
            avail = w - 24 - gap * (len(row) - 1)
            cx = x + 12
            for c, sh in zip(row, shares):
                cw = avail * sh / total
                label, sub = c[0], c[1]
                self._fit(label, 13.5, cw - 12, True, 'chip %s in %s' % (label, key))
                if sub:
                    self._fit(sub, 12, cw - 12, False, 'chip text of %s in %s' % (label, key))
                p.append('<rect x="%g" y="%g" width="%g" height="%g" rx="6" class="lx-chip" '
                         'stroke="%s" stroke-width="1.5"/>' % (cx, cy, cw, row_h, fill))
                if sub:
                    p.append('<text x="%g" y="%g" text-anchor="middle" font-size="13.5" '
                             'font-weight="700" class="lx-fg">%s</text>' %
                             (cx + cw / 2, cy + 21, esc(label)))
                    p.append('<text x="%g" y="%g" text-anchor="middle" font-size="12" '
                             'class="lx-dim">%s</text>' % (cx + cw / 2, cy + 39, esc(sub)))
                else:
                    p.append('<text x="%g" y="%g" text-anchor="middle" font-size="13.5" '
                             'font-weight="700" class="lx-fg">%s</text>' %
                             (cx + cw / 2, cy + 30, esc(label)))
                cx += cw + gap
            cy += row_h + gap
        needed = cy - y
        if needed - gap + 12 > h + 0.5:
            raise SystemExit('%s: card %s needs height %.0f and has %.0f' %
                             (self.name, key, needed - gap + 12, h))
        self.parts.append(''.join(p))

    def note(self, x, y, w, heading, lines):
        """Plain text on the page (theme colours), no box."""
        self._fit(heading, 13.5, w, True, 'note heading')
        p = ['<text x="%g" y="%g" font-size="13.5" font-weight="700" class="lx-fg">%s</text>' %
             (x, y, esc(heading))]
        for i, ln in enumerate(lines):
            self._fit(ln, 12.5, w, False, 'note line')
            p.append('<text x="%g" y="%g" font-size="12.5" class="lx-dim">%s</text>' %
                     (x, y + 20 + 17 * i, esc(ln)))
        self.parts.append(''.join(p))

    def arrow(self, x1, y1, x2, y2, label=None, label_at=0.5, dashed=False, side='r'):
        """A straight arrow, vertical or horizontal. A label sits beside its middle."""
        cls = 'lx-line lx-dash' if dashed else 'lx-line'
        self.parts.append('<line x1="%g" y1="%g" x2="%g" y2="%g" class="%s" '
                          'marker-end="url(#lx-head)"/>' % (x1, y1, x2, y2, cls))
        if label:
            mx = x1 + (x2 - x1) * label_at
            my = y1 + (y2 - y1) * label_at
            if side == 'r':
                self.parts.append('<text x="%g" y="%g" font-size="12" class="lx-label">%s</text>'
                                  % (mx + 8, my + 4, esc(label)))
            else:
                self.parts.append('<text x="%g" y="%g" font-size="12" text-anchor="end" '
                                  'class="lx-label">%s</text>' % (mx - 8, my + 4, esc(label)))

    def line(self, x1, y1, x2, y2):
        """A plain line, no head."""
        self.parts.append('<line x1="%g" y1="%g" x2="%g" y2="%g" class="lx-line"/>' %
                          (x1, y1, x2, y2))

    def poly(self, points, dashed=False):
        """An arrow that bends: a list of (x, y) points, the head on the last."""
        cls = 'lx-line lx-dash' if dashed else 'lx-line'
        self.parts.append('<polyline points="%s" class="%s" marker-end="url(#lx-head)"/>' %
                          (' '.join('%g,%g' % pt for pt in points), cls))

    def above(self, x, y, label):
        """A short label centred on a point."""
        self.parts.append('<text x="%g" y="%g" font-size="12" text-anchor="middle" '
                          'class="lx-label">%s</text>' % (x, y, esc(label)))

    # ---- output --------------------------------------------------------------------------
    def svg(self, inline):
        css = [
            '.lx-fg{fill:var(--lx-fg,#1f2937)}',
            '.lx-dim{fill:var(--lx-dim,#475569)}',
            '.lx-label{fill:var(--lx-dim,#475569);stroke:var(--lx-bg,#ffffff);stroke-width:4;'
            'paint-order:stroke}',
            '.lx-line{stroke:var(--lx-line,#64748b);stroke-width:2;fill:none}',
            '.lx-dash{stroke-dasharray:6 5}',
            '.lx-card{fill:var(--lx-card,#f8fafc)}',
            '.lx-chip{fill:var(--lx-chip,#ffffff)}',
            '#lx-head path{fill:var(--lx-line,#64748b)}',
        ]
        if not inline:
            css += [
                '@media (prefers-color-scheme:dark){svg{--lx-fg:#e5e7eb;--lx-dim:#b6c0cf;'
                '--lx-line:#94a3b8;--lx-bg:#0f172a;--lx-card:#162033;--lx-chip:#0f172a}}',
            ]
        head = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" width="%d" '
                'height="%d" role="img" aria-labelledby="%s-t %s-d" font-family=\'%s\'%s>' %
                (self.w, self.h, self.w, self.h, self.name, self.name, FONT,
                 ' class="lx"' if inline else ''))
        out = [head,
               '<title id="%s-t">%s</title>' % (self.name, esc(self.title)),
               '<desc id="%s-d">%s</desc>' % (self.name, esc(self.description)),
               '<defs><marker id="lx-head" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="8" '
               'markerHeight="8" orient="auto"><path d="M0 0 L10 5 L0 10 z"/></marker></defs>',
               '<style>%s</style>' % ''.join(css)]
        out += self.parts
        out.append('</svg>')
        return '\n'.join(out) + '\n'


# ====================================================================================== pictures

def architecture():
    d = Diagram('architecture-map', 960, 936,
                'How the four libxmsg libraries fit together',
                'From the tools you write at the top, through libcosmos, libxmsg and libhdlc, '
                'to a synchronous HDLC line or a TCP stream and the SINTRAN III machine.')
    # The tools.
    d.box('t_gw', 30, 20, 210, 76, 'Telnet gateway', ['a user on telnet reaches', 'a SINTRAN terminal'], 'app')
    d.box('t_th', 260, 20, 210, 76, 'Terminal host', ['a SINTRAN user types', 'CONNECT-TO our system'], 'app')
    d.box('t_fc', 490, 20, 210, 76, 'File client', ['read, write and list', 'files on SINTRAN'], 'app')
    d.box('t_fs', 720, 20, 210, 76, 'File server', ['SINTRAN reads and lists', 'files of ours'], 'app')

    # libcosmos on the right.
    d.card('cosmos', 490, 150, 440, 185, 'libcosmos', 'COSMOS file access: the client and the server', 'core',
           [[('client', 'fa_client'), ('server', 'fa_server'), ('server_xmsg', 'on a node')],
            [('messages', 'fa_*, qform'), ('password', 'SINTRAN fold')]])
    d.arrow(595, 96, 595, 150)
    d.arrow(825, 96, 825, 150)

    # The text between the left arrows.
    d.note(150, 190, 200, 'Your program supplies', ['the transport (bytes out),', 'the clock, a place for', 'the message counts and', 'a log sink: xmsg_ports.h'])
    d.arrow(135, 96, 135, 385)
    d.arrow(365, 96, 365, 385)
    d.arrow(710, 335, 710, 385, 'message bodies', 0.5)

    # libxmsg.
    d.card('xmsg', 30, 385, 900, 185, 'libxmsg', 'The XMSG node: the link, the datagrams, names and terminal sessions', 'core',
           [[('console', 'login, commands', 1), ('auth', 'users, passwords', 1), ('term', 'telnet, line editor', 1), ('tad', 'asker and responder', 1)],
            [('node', 'sessions, ports, counts', 1), ('xrout', 'names and routes', 1), ('lapb', 'the ND link', 1), ('sintran', '14-byte header', 1)]])

    # libhdlc and libxmsg_tcp.
    d.card('hdlc', 30, 620, 560, 120, 'libhdlc', 'Frames on a line or a byte stream', 'frame',
           [[('hdlc', 'bits, CRC-16', 1), ('byte_frame', 'RFC 1662', 1), ('control_frame', 'gateway commands', 1.2), ('rings', 'byte queues', 1)]])
    d.card('tcp', 620, 620, 310, 120, 'libxmsg_tcp', 'Optional: HDLC over TCP, for PCs', 'tr',
           [[('listen', 'or connect', 1), ('recv, send', 'one peer', 1)]])
    d.arrow(310, 570, 310, 620, 'frames', 0.5)
    d.arrow(775, 570, 775, 620, 'bytes', 0.5)

    # The line and the machine.
    d.box('line', 30, 790, 560, 56, 'Synchronous HDLC line', ['a board: ESP32-S2 driver in libhdlc'], 'media')
    d.box('stream', 620, 790, 310, 56, 'TCP stream', ['nd100x --hdlc, a gateway'], 'tr')
    d.arrow(310, 740, 310, 790)
    d.arrow(775, 740, 775, 790)
    d.box('nd', 30, 880, 900, 40, 'SINTRAN III machine: a real ND, or the nd100x emulator', [], 'ext')
    d.arrow(310, 846, 310, 880)
    d.arrow(775, 846, 775, 880)
    return d


def libhdlc():
    d = Diagram('libhdlc-map', 960, 700,
                'What libhdlc does with a frame',
                'A frame from the link layer leaves on a synchronous line with a CRC, bit stuffing '
                'and flags, or on a byte stream with escapes and flags; gateway commands use their '
                'own address and check; rings pass bytes between tasks.')
    d.box('frame', 30, 190, 150, 90, 'A frame', ['address, control,', 'information'], 'core')
    # Lane A
    d.note(215, 45, 700, 'A synchronous line (hdlc.h)', [])
    d.box('a1', 215, 60, 140, 76, 'CRC-16', ['over the frame,', 'two check bytes'], 'frame')
    d.box('a2', 395, 60, 140, 76, 'Bit stuffing', ['a 0 after every', 'five 1 bits'], 'frame')
    d.box('a3', 575, 60, 140, 76, 'Flags', ['0x7E either end,', 'bits LSB first'], 'frame')
    d.box('a4', 755, 60, 175, 76, 'The line', ['SPI on an ESP32-S2'], 'media')
    d.arrow(355, 98, 395, 98)
    d.arrow(535, 98, 575, 98)
    d.arrow(715, 98, 755, 98)
    # Lane B
    d.note(215, 185, 700, 'A byte stream: USB serial, TCP (byte_frame.h)', [])
    d.box('b1', 215, 200, 140, 76, 'FCS', ['check bytes, or', 'left to the host'], 'frame')
    d.box('b2', 395, 200, 140, 76, 'Escapes', ['0x7E and 0x7D;', 'USB also < 0x20'], 'frame')
    d.box('b3', 575, 200, 140, 76, 'Flags', ['0x7E either end,', 'runs are idle'], 'frame')
    d.box('b4', 755, 200, 175, 76, 'The stream', ['serial port or TCP'], 'tr')
    d.arrow(355, 238, 395, 238)
    d.arrow(535, 238, 575, 238)
    d.arrow(715, 238, 755, 238)
    # Lane C
    d.note(215, 325, 700, 'Commands for gateway firmware (control_frame.h)', [])
    d.box('c1', 215, 340, 140, 76, 'Address 0xFE', ['no data frame', 'uses it'], 'frame')
    d.box('c2', 395, 340, 140, 76, 'Check bytes', ['CRC not inverted:', 'residue is 0'], 'frame')
    d.box('c3', 575, 340, 355, 76, 'The firmware keeps it', ['a text command, a reply, a log line or', 'statistics; it never reaches the line'], 'ok')
    d.arrow(355, 378, 395, 378)
    d.arrow(535, 378, 575, 378)
    # frame to the three lanes
    d.line(180, 238, 197, 238)
    d.poly([(197, 238), (197, 98), (215, 98)])
    d.arrow(197, 238, 215, 238)
    d.poly([(197, 238), (197, 378), (215, 378)])
    # rings
    d.card('rings', 30, 470, 900, 120, 'Between tasks and interrupts', 'Byte queues between tasks, threads or an interrupt handler', 'frame',
           [[('spsc_ring', 'one writer, one reader, no lock', 1.2), ('ring_buffer', 'any number of tasks, with a lock', 1.2), ('hot_path', 'per-byte code in fast RAM', 1)]])
    d.note(30, 625, 900, 'Receiving runs the same steps backwards',
           ['Hunt for a flag, undo the stuffing or escapes, check the FCS. 0x7D followed by a flag is an abort:',
            'the frame is dropped and is not counted as an FCS error. A run of flags is idle fill, not a frame.'])
    return d


def libxmsg():
    d = Diagram('libxmsg-map', 960, 660,
                'The layers of one libxmsg node',
                'From the console and terminal sessions at the top, through names, the node, the '
                'SINTRAN header and the LAPB link, to the byte framer; the program supplies the '
                'transport, clock, count store and log.')
    rows = [
        ('console, auth, term', ['login, commands, telnet and the line editor: what a user sees'], 'core'),
        ('tad, xrout', ['terminal sessions (asker and responder); names and routes'], 'core'),
        ('node', ['sessions, ports, datagram numbers, fragments, the acknowledgement duty'], 'core'),
        ('SINTRAN header', ['14 bytes in front of every datagram, with its checksum'], 'core'),
        ('lapb', ['the ND link: SABM, numbered frames, resend, T1 and T3 timers'], 'core'),
        ('byte framer', ['libhdlc byte_frame: flags and escapes, or whole frames'], 'frame'),
    ]
    ys = []
    for i, (t, ln, k) in enumerate(rows):
        y = 30 + i * 84
        ys.append(y)
        d.box('r%d' % i, 30, y, 610, 62, t, ln, k)
        if i:
            d.arrow(310, ys[i - 1] + 62, 310, y)
            d.arrow(360, y, 360, ys[i - 1] + 62)
    # what the program supplies
    d.note(680, 24, 250, 'Your program supplies', ['(xmsg_ports.h, once, at start)'])
    d.box('p_log', 680, 114, 250, 62, 'Log sink', ['one line at a time'], 'app')
    d.box('p_store', 680, 198, 250, 62, 'Count store', ['message counts per peer'], 'app')
    d.box('p_clock', 680, 366, 250, 62, 'The clock', ['now_ms in every call'], 'app')
    d.box('p_tr', 680, 450, 250, 62, 'Transport', ['write; must not block'], 'app')
    d.arrow(680, 145, 640, 145, None, 0.5, True)
    d.arrow(680, 229, 640, 229, None, 0.5, True)
    d.arrow(680, 397, 640, 397, None, 0.5, True)
    d.arrow(680, 481, 640, 481, None, 0.5, True)
    d.note(30, 560, 900, 'How a program drives it',
           ['Bytes come in through xmsg_node_feed(), time through xmsg_node_tick(); bytes go out through the transport.',
            'No threads, no sockets, no memory allocation: every call comes from the one loop that ticks.',
            'A message goes down the stack to the transport; received bytes climb back up it.'])
    return d


def libxmsg_tcp():
    d = Diagram('libxmsg_tcp-map', 960, 340,
                'libxmsg_tcp: HDLC over TCP for a PC',
                'The node writes bytes through xmsg_tcp to a TCP peer and feeds what the socket '
                'receives back into the node; four steps make up the loop a program writes.')
    d.box('node', 30, 40, 250, 90, 'xmsg node', ['libxmsg; framing set to', 'the byte stream form'], 'core')
    d.box('tcp', 355, 40, 250, 90, 'xmsg_tcp', ['listen or connect,', 'one peer at a time'], 'tr')
    d.box('peer', 680, 40, 250, 90, 'The TCP peer', ['nd100x --hdlc,', 'or a gateway'], 'ext')
    d.arrow(280, 75, 355, 75)
    d.arrow(605, 75, 680, 75)
    d.arrow(355, 100, 280, 100)
    d.arrow(680, 100, 605, 100)
    d.above(318, 66, 'bytes out')
    d.above(318, 118, 'bytes in')
    d.note(30, 175, 900, 'The loop a program writes around it', [])
    d.box('s1', 30, 190, 210, 80, '1  A peer appears', ['xmsg_node_link_start()'], 'app')
    d.box('s2', 260, 190, 210, 80, '2  Bytes arrive', ['xmsg_tcp_recv(), then', 'xmsg_node_feed()'], 'app')
    d.box('s3', 490, 190, 210, 80, '3  The peer goes', ['recv returns negative:', 'xmsg_node_transport_lost()'], 'app')
    d.box('s4', 720, 190, 210, 80, '4  Every turn', ['xmsg_node_tick()'], 'app')
    d.note(30, 305, 900, 'Windows, Linux and other POSIX systems; nothing blocks except connect.', [])
    return d


def libcosmos():
    d = Diagram('libcosmos-map', 1000, 560,
                'libcosmos: the client and the server of COSMOS file access',
                'The client reads, writes and lists files on a SINTRAN machine through a libxmsg '
                'node. The server has no carrier and no files: a carrier hands it messages and the '
                'program answers its storage jobs.')
    xs = [30, 285, 540, 795]
    w = 175
    d.note(30, 36, 940, 'Client: your tool reads, writes and lists files on SINTRAN', [])
    d.box('c0', xs[0], 50, w, 76, 'Your tool', ['fa_client_read,', 'write, list'], 'app')
    d.box('c1', xs[1], 50, w, 76, 'fa_client', ['reserve, open, read or', 'write blocks, close'], 'core')
    d.box('c2', xs[2], 50, w, 76, 'libxmsg node', ['the link and ports'], 'core')
    d.box('c3', xs[3], 50, w, 76, 'SINTRAN', ['*FA-SERVER'], 'ext')
    for i, lab in enumerate(['calls', 'messages', 'link']):
        d.arrow(xs[i] + w, 88, xs[i + 1], 88)
        d.above(xs[i] + w + 40, 80, lab)
    d.note(30, 176, 940, 'Server: SINTRAN reads and lists files of yours', [])
    d.box('s0', xs[0], 190, w, 76, 'SINTRAN', ['COPY-FILE, LIST-FILES'], 'ext')
    d.box('s1', xs[1], 190, w, 76, 'The carrier', ['server_xmsg on a node,', 'or your own XMSG ports'], 'core')
    d.box('s2', xs[2], 190, w, 76, 'fa_server', ['seats, acks, replies,', 'data messages'], 'core')
    d.box('s3', xs[3], 190, w, 76, 'Your storage', ['open, read, write,', 'close, next entry'], 'app')
    for i, lab in enumerate(['letters', 'bodies', 'jobs']):
        d.arrow(xs[i] + w, 228, xs[i + 1], 228)
        d.above(xs[i] + w + 40, 220, lab)
    d.note(30, 312, 940, 'The server opens no files and decides no access rights',
           ['At most one job per conversation is outstanding, and the answer may come later (a slow',
            'card): fa_server_job_done().'])
    d.card('common', 30, 390, 940, 120, 'cosmos::common', 'Shared by both sides; needs nothing else', 'core',
           [[('qform', 'the tagged value format', 1), ('fa_requests, fa_replies', 'message layouts', 1.3), ('fa_envelope', 'counters, tokens', 1), ('password', 'the SINTRAN fold', 1)]])
    return d


PICTURES = {
    'architecture-map': architecture,
    'libhdlc-map': libhdlc,
    'libxmsg-map': libxmsg,
    'libxmsg_tcp-map': libxmsg_tcp,
    'libcosmos-map': libcosmos,
}


def render(name, inline):
    return PICTURES[name]().svg(inline)


def main():
    check = '--check' in sys.argv[1:]
    bad = 0
    for name in sorted(PICTURES):
        path = os.path.join(OUT, name + '.svg')
        want = render(name, False)
        if check:
            have = open(path, encoding='utf-8', newline='').read() if os.path.exists(path) else None
            if have != want:
                print('%s is out of date: run python3 extras/tools/gen_diagrams.py' % path)
                bad += 1
        else:
            with open(path, 'w', encoding='utf-8', newline='\n') as f:
                f.write(want)
            print('wrote', os.path.relpath(path, ROOT))
        render(name, True)  # the inline form must draw too
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
