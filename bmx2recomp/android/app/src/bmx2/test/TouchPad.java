package bmx2.test;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.util.SparseArray;
import android.view.MotionEvent;
import android.view.View;

/** On-screen controls: a stick on the left (also the d-pad), the four face buttons on the
 *  right, L1 L2 R1 R2 at the top corners, Select and Start, and a menu button. They play pad
 *  slot 4 (plat_android.c: the game reads it while no real pad is connected) and hide when a
 *  pad is used; a touch brings them back. */
final class TouchPad extends View {
    private static final int STICK = -1;
    private static final class Btn {
        final int bit; final String label; final boolean round; final int color; final RectF r = new RectF();
        Btn(int bit, String label, boolean round) { this(bit, label, round, 0); }
        Btn(int bit, String label, boolean round, int color) { this.bit = bit; this.label = label; this.round = round; this.color = color; }
    }
    // bits above 0xffff: the triggers (L2 0x10000, R2 0x20000) and the menu (0x40000)
    private static final int L2 = 0x10000, R2 = 0x20000, MENU = 0x40000;
    private final Btn[] btns = {
        // the PS2 face buttons, drawn as shapes in their PS2 colours (no font needed)
        new Btn(Pads.A, "cross", true, 0xff7cb2e8), new Btn(Pads.B, "circle", true, 0xffff6666),
        new Btn(Pads.X, "square", true, 0xffff99cc), new Btn(Pads.Y, "triangle", true, 0xff40e0b0),
        new Btn(Pads.LB, "L1", false), new Btn(L2, "L2", false), new Btn(Pads.RB, "R1", false), new Btn(R2, "R2", false),
        new Btn(Pads.BACK, "SELECT", false), new Btn(Pads.START, "START", false), new Btn(MENU, "menu", false),
    };
    private final SparseArray<Integer> owner = new SparseArray<>();   // pointer id -> button bit, or STICK
    private int stickId = -1;
    private float sx, sy, kx, ky, unit;   // stick centre, knob, size unit
    private int held, sent = -1, sentLx, sentLy;
    private boolean hidden, menuDown, menuOpen;   // menuOpen: the in-game menu shows (no Select, Start)
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG), text = new Paint(Paint.ANTI_ALIAS_FLAG);

    TouchPad(Context c) {
        super(c);
        fill.setStyle(Paint.Style.FILL);
        line.setStyle(Paint.Style.STROKE);
        text.setTextAlign(Paint.Align.CENTER);
        text.setColor(0xccffffff);
    }

    /** a real pad was used (true) or the last one went (false) */
    void setPadConnected(boolean on) {
        if (on == hidden) return;
        hidden = on;
        if (on) { held = 0; stickId = -1; owner.clear(); Native.pad(4, false, 0, 0, 0, 0, 0, 0, 0); sent = -1; }
        else send();
        invalidate();
    }

    /** the in-game menu opened or closed: Select and Start hide while it shows (they would cover its hint line;
     *  the menu does not use them alone, and the menu button or circle closes it) */
    void setMenuOpen(boolean on) {
        if (on == menuOpen) return;
        menuOpen = on;
        if (on) for (int i = owner.size() - 1; i >= 0; i--) if (gone(owner.valueAt(i))) owner.removeAt(i);
        held &= on ? ~(Pads.BACK | Pads.START) : ~0;
        send();
        invalidate();
    }
    private boolean gone(int bit) { return menuOpen && (bit == Pads.BACK || bit == Pads.START); }

    @Override protected void onSizeChanged(int w, int h, int ow, int oh) {
        unit = Math.min(w, h) / 10f;
        float u = unit, fx = w - 2.7f * u, fy = h - 2.9f * u, o = 1.3f * u, br = 0.72f * u;
        place(0, fx, fy + o, br); place(1, fx + o, fy, br); place(2, fx - o, fy, br); place(3, fx, fy - o, br);
        rect(5, 1.3f * u, 0.9f * u, 0.95f * u, 0.5f * u); rect(4, 3.5f * u, 0.9f * u, 0.95f * u, 0.5f * u);
        rect(6, w - 3.5f * u, 0.9f * u, 0.95f * u, 0.5f * u); rect(7, w - 1.3f * u, 0.9f * u, 0.95f * u, 0.5f * u);
        rect(8, w / 2f - 1.5f * u, h - 0.7f * u, 0.8f * u, 0.35f * u); rect(9, w / 2f + 1.5f * u, h - 0.7f * u, 0.8f * u, 0.35f * u);
        rect(10, w / 2f, 0.7f * u, 0.5f * u, 0.4f * u);
        sx = kx = 2.4f * u; sy = ky = h - 2.6f * u;
        text.setTextSize(0.55f * u);
        line.setStrokeWidth(Math.max(2, u / 20));
        sent = -1;
        send();   // the game sees the touch pad as connected from the start
    }
    private void place(int i, float x, float y, float r) { btns[i].r.set(x - r, y - r, x + r, y + r); }
    private void rect(int i, float x, float y, float hw, float hh) { btns[i].r.set(x - hw, y - hh, x + hw, y + hh); }

    private int hit(float x, float y) {
        float slack = unit * 0.25f;   // a little outside the drawn shape still counts
        for (Btn b : btns) if (!gone(b.bit) && x >= b.r.left - slack && x <= b.r.right + slack && y >= b.r.top - slack && y <= b.r.bottom + slack) return b.bit;
        return 0;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (hidden) { setPadConnected(false); }
        int a = e.getActionMasked();
        if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) {
            int i = e.getActionIndex(), id = e.getPointerId(i);
            float x = e.getX(i), y = e.getY(i);
            int b = hit(x, y);
            if (b != 0) owner.put(id, b);
            else if (x < getWidth() / 2f && y > getHeight() * 0.3f && stickId < 0) {   // the stick starts where the thumb lands
                stickId = id; owner.put(id, STICK); sx = kx = x; sy = ky = y;
            }
        } else if (a == MotionEvent.ACTION_MOVE) {
            for (int i = 0; i < e.getPointerCount(); i++) {
                int id = e.getPointerId(i);
                Integer o = owner.get(id);
                if (o == null) continue;
                if (o == STICK) { kx = e.getX(i); ky = e.getY(i); }
                else if (o != MENU) { int b = hit(e.getX(i), e.getY(i)); if (b != 0 && b != MENU) owner.put(id, b); }   // slide between buttons
            }
        } else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_POINTER_UP || a == MotionEvent.ACTION_CANCEL) {
            if (a == MotionEvent.ACTION_CANCEL) { owner.clear(); stickId = -1; }
            else {
                int id = e.getPointerId(e.getActionIndex());
                if (id == stickId) stickId = -1;
                owner.remove(id);
            }
        }
        held = 0;
        boolean menu = false;
        for (int i = 0; i < owner.size(); i++) { int b = owner.valueAt(i); if (b == MENU) menu = true; else if (b != STICK) held |= b; }
        if (menu && !menuDown) Native.back();
        menuDown = menu;
        if (stickId < 0) { kx = sx; ky = sy; }
        send();
        invalidate();
        return true;
    }

    private void send() {
        if (hidden) return;
        float r = 1.4f * unit, dx = r > 0 ? (kx - sx) / r : 0, dy = r > 0 ? (ky - sy) / r : 0;
        float m = (float) Math.hypot(dx, dy);
        if (m > 1) { dx /= m; dy /= m; }
        int dpad = (dx < -0.55f ? Pads.LEFT : dx > 0.55f ? Pads.RIGHT : 0) | (dy < -0.55f ? Pads.UP : dy > 0.55f ? Pads.DOWN : 0);
        int lx = Math.round(dx * 32767), ly = Math.round(-dy * 32767);
        int buttons = (held & 0xffff) | dpad;
        int state = buttons | (held & (L2 | R2));
        if (state == sent && lx == sentLx && ly == sentLy) return;
        sent = state; sentLx = lx; sentLy = ly;
        Native.pad(4, true, buttons, (held & L2) != 0 ? 255 : 0, (held & R2) != 0 ? 255 : 0, lx, ly, 0, 0);
    }

    private final Paint mark = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final android.graphics.Path path = new android.graphics.Path();
    /** the PS2 symbol of a face button, or the three lines of the menu button */
    private void symbol(Canvas c, Btn b) {
        float x = b.r.centerX(), y = b.r.centerY(), s = b.r.width() * 0.25f;
        mark.setStyle(Paint.Style.STROKE); mark.setStrokeCap(Paint.Cap.ROUND); mark.setStrokeJoin(Paint.Join.ROUND);
        mark.setStrokeWidth(unit * 0.11f);
        mark.setColor(b.color != 0 ? b.color : 0xccffffff);
        switch (b.label) {
            case "cross": c.drawLine(x - s, y - s, x + s, y + s, mark); c.drawLine(x - s, y + s, x + s, y - s, mark); break;
            case "circle": c.drawCircle(x, y, s * 1.1f, mark); break;
            case "square": c.drawRect(x - s, y - s, x + s, y + s, mark); break;
            case "triangle":
                path.reset(); path.moveTo(x, y - s * 1.2f); path.lineTo(x + s * 1.2f, y + s * 0.85f); path.lineTo(x - s * 1.2f, y + s * 0.85f); path.close();
                c.drawPath(path, mark); break;
            default:   // menu
                float w = b.r.height() * 0.4f, g = b.r.height() * 0.2f;
                mark.setStrokeWidth(unit * 0.07f);
                for (int i = -1; i <= 1; i++) c.drawLine(x - w, y + i * g, x + w, y + i * g, mark);
        }
    }

    @Override protected void onDraw(Canvas c) {
        if (hidden) return;
        // the stick: base and knob
        fill.setColor(0x30ffffff); line.setColor(0x60ffffff);
        c.drawCircle(sx, sy, 1.4f * unit, fill); c.drawCircle(sx, sy, 1.4f * unit, line);
        float dx = kx - sx, dy = ky - sy, m = (float) Math.hypot(dx, dy), lim = 1.4f * unit;
        if (m > lim) { dx *= lim / m; dy *= lim / m; }
        fill.setColor(stickId >= 0 ? 0x90ffffff : 0x60ffffff);
        c.drawCircle(sx + dx, sy + dy, 0.65f * unit, fill);
        for (Btn b : btns) {
            if (gone(b.bit)) continue;
            boolean on = b.bit == MENU ? menuDown : (held & b.bit) != 0;
            fill.setColor(on ? 0x90ffffff : 0x38ffffff);
            if (b.round) { c.drawOval(b.r, fill); c.drawOval(b.r, line); }
            else { float rr = unit * 0.25f; c.drawRoundRect(b.r, rr, rr, fill); c.drawRoundRect(b.r, rr, rr, line); }
            if (b.round || b.bit == MENU) { symbol(c, b); continue; }
            float ts = b.label.length() > 2 ? 0.32f * unit : 0.45f * unit;
            text.setTextSize(ts);
            c.drawText(b.label, b.r.centerX(), b.r.centerY() + ts * 0.36f, text);
        }
    }
}
