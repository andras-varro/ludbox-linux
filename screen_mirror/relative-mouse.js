// Relative mouse mode for the noVNC viewer of arca_mirror.
//
// A control-bar button locks the pointer to the canvas and asks the server for the RFB QEMU
// Pointer Motion Change pseudo-encoding. Once the server confirms with its rectangle, the
// movement of the locked pointer, in framebuffer pixels, goes out as offsets from 0x7FFF;
// buttons and wheel keep noVNC's handling. Esc leaves the lock and returns to absolute positions.
//
// fetch-novnc.sh copies this file to www/ and checks that every noVNC name used here exists.
import RFB from "./core/rfb.js";
import _ from "./app/localization.js";
import UI from "./app/ui.js";

const ENC_POINTER_MOTION_CHANGE = -257;
const CENTER = 0x7FFF;
const CONFIRM_MS = 1000;
const BUTTON_ID = "arca_relmouse_button";

const REQUIRED_PROTO = ["_sendEncodings", "_handleRect", "_handleMouse", "_sendMouse"];
const REQUIRED_MESSAGES = ["clientEncodings", "pointerEvent", "extendedPointerEvent"];

const states = new WeakMap();
const wantedSocks = new WeakSet();
let current = null;
let button = null;

function stateOf(rfb) {
    let st = states.get(rfb);
    if (!st) {
        st = { want: false, active: false, timer: null, rx: 0, ry: 0 };
        states.set(rfb, st);
    }
    return st;
}

function missingNames() {
    const missing = [];

    for (const n of REQUIRED_PROTO) {
        if (typeof RFB.prototype[n] !== "function") {
            missing.push("RFB.prototype." + n);
        }
    }
    for (const n of REQUIRED_MESSAGES) {
        if (!RFB.messages || typeof RFB.messages[n] !== "function") {
            missing.push("RFB.messages." + n);
        }
    }
    if (typeof RFB._convertButtonMask !== "function") {
        missing.push("RFB._convertButtonMask");
    }
    if (typeof UI.showStatus !== "function") {
        missing.push("UI.showStatus");
    }
    return missing;
}

function clamp16(v) {
    return Math.max(-32767, Math.min(32767, v));
}

function sendRel(rfb, dx, dy, mask) {
    if (rfb._rfbConnectionState !== "connected" || rfb._viewOnly) {
        return;
    }
    const x = CENTER + dx;
    const y = CENTER + dy;

    if (rfb._extendedPointerEventSupported && (mask & 0x7f80)) {
        RFB.messages.extendedPointerEvent(rfb._sock, x, y, mask);
    } else {
        RFB.messages.pointerEvent(rfb._sock, x, y, mask);
    }
}

function sendMotion(rfb, st, ev) {
    // movementX/Y are page pixels; the viewer shows each framebuffer pixel `scale` page pixels wide.
    const scale = rfb._display.scale;

    if (!(scale > 0)) {
        return;
    }
    st.rx += ev.movementX / scale;
    st.ry += ev.movementY / scale;
    let dx = Math.trunc(st.rx);
    let dy = Math.trunc(st.ry);

    st.rx -= dx;
    st.ry -= dy;
    const mask = RFB._convertButtonMask(ev.buttons);

    while (dx !== 0 || dy !== 0) {
        const sx = clamp16(dx);
        const sy = clamp16(dy);

        sendRel(rfb, sx, sy, mask);
        dx -= sx;
        dy -= sy;
    }
}

function setButtonState(on) {
    if (button) {
        button.classList.toggle("noVNC_selected", on);
    }
}

function leave(rfb) {
    const st = stateOf(rfb);

    clearTimeout(st.timer);
    st.timer = null;
    st.active = false;
    st.rx = 0;
    st.ry = 0;
    setButtonState(false);
    if (st.want) {
        st.want = false;
        wantedSocks.delete(rfb._sock);
        rfb._sendEncodings();
    }
}

function enter(rfb) {
    const st = stateOf(rfb);

    if (st.want || rfb._rfbConnectionState !== "connected") {
        return;
    }
    st.want = true;
    wantedSocks.add(rfb._sock);
    setButtonState(true);
    // Chrome returns a promise that rejects when the lock is refused, and noVNC's error handler
    // shows its error page on any unhandled rejection; the pointerlockerror handler leaves the mode.
    const lock = rfb._canvas.requestPointerLock();
    if (lock && typeof lock.catch === "function") {
        lock.catch(() => {});
    }
    rfb._sendEncodings();
    st.timer = setTimeout(() => {
        st.timer = null;
        if (!st.active) {
            document.exitPointerLock();
            leave(rfb);
            UI.showStatus(_("The unit offers no relative mouse mode"), "warning");
        }
    }, CONFIRM_MS);
}

function onLockChange() {
    if (!current) {
        return;
    }
    if (document.pointerLockElement !== current._canvas && stateOf(current).want) {
        leave(current);
    }
}

function onLockError() {
    if (current && stateOf(current).want) {
        leave(current);
        UI.showStatus(_("The browser refused to lock the pointer"), "warning");
    }
}

function install() {
    const origSendEncodings = RFB.prototype._sendEncodings;
    const origHandleRect = RFB.prototype._handleRect;
    const origHandleMouse = RFB.prototype._handleMouse;
    const origSendMouse = RFB.prototype._sendMouse;
    const origClientEncodings = RFB.messages.clientEncodings;

    RFB.messages.clientEncodings = function (sock, encs) {
        if (wantedSocks.has(sock)) {
            encs.push(ENC_POINTER_MOTION_CHANGE);
        }
        return origClientEncodings.call(this, sock, encs);
    };

    RFB.prototype._sendEncodings = function () {
        current = this;
        return origSendEncodings.apply(this, arguments);
    };

    RFB.prototype._handleRect = function () {
        if (this._FBU.encoding === ENC_POINTER_MOTION_CHANGE) {
            const st = stateOf(this);

            st.active = this._FBU.x === 0 && st.want;
            if (st.active) {
                clearTimeout(st.timer);
                st.timer = null;
            }
            return true;
        }
        return origHandleRect.apply(this, arguments);
    };

    RFB.prototype._handleMouse = function (ev) {
        const st = stateOf(this);

        if (!st.active || document.pointerLockElement !== this._canvas) {
            return origHandleMouse.apply(this, arguments);
        }
        ev.stopPropagation();
        ev.preventDefault();
        if (ev.type === "mousemove") {
            sendMotion(this, st, ev);
        } else if (ev.type === "mousedown" || ev.type === "mouseup") {
            this._mouseButtonMask = RFB._convertButtonMask(ev.buttons);
            sendRel(this, 0, 0, this._mouseButtonMask);
        }
    };

    RFB.prototype._sendMouse = function (x, y, mask) {
        if (stateOf(this).active) {
            sendRel(this, 0, 0, mask);
            return;
        }
        return origSendMouse.apply(this, arguments);
    };
}

function addButton() {
    const style = document.createElement("style");

    style.textContent = ":root:not(.noVNC_connected) #" + BUTTON_ID + " { display: none; }";
    document.head.appendChild(style);

    const icon = "data:image/svg+xml," + encodeURIComponent(
        '<svg xmlns="http://www.w3.org/2000/svg" width="25" height="25" viewBox="0 0 25 25">' +
        '<rect x="7.5" y="3.5" width="10" height="18" rx="5" fill="none" stroke="#fff" stroke-width="1.5"/>' +
        '<path d="M12.5 3.5v7M7.5 10.5h10" fill="none" stroke="#fff" stroke-width="1.5"/></svg>');

    button = document.createElement("input");
    button.type = "image";
    button.alt = "Relative mouse";
    button.src = icon;
    button.id = BUTTON_ID;
    button.className = "noVNC_button";
    button.title = _("Relative mouse");
    button.addEventListener("click", () => {
        if (!current) {
            return;
        }
        if (stateOf(current).want) {
            document.exitPointerLock();
            leave(current);
        } else {
            enter(current);
        }
    });
    const anchor = document.getElementById("noVNC_view_drag_button");

    anchor.parentNode.insertBefore(button, anchor);
}

const missing = missingNames();

if (missing.length > 0) {
    console.error("relative-mouse: noVNC lacks " + missing.join(", ") + "; relative mode is off");
} else {
    install();
    document.addEventListener("pointerlockchange", onLockChange);
    document.addEventListener("pointerlockerror", onLockError);
    addButton();
}
