const fieldColor = "#080f18";
const glyphColors = {
    "#": "#667f97",
    ".": "#478bb7",
    ":": "#61b4de",
    "o": "#8be9ff",
    "O": "#baf5ff",
    "@": "#effcff"
};
const peerColors = ["#c1a5ff", "#8ce7aa", "#ff9cb4", "#87b5ff"];

class AsciiRenderer {
    constructor(canvas, width, height) {
        this.canvas = canvas;
        this.ctx = canvas.getContext("2d");
        this.width = width;
        this.height = height;
        this.cellWidth = 10;
        this.cellHeight = 16;
        this.canvas.width = width * this.cellWidth;
        this.canvas.height = height * this.cellHeight;
        this.ctx.font = "14px monospace";
        this.ctx.textBaseline = "middle";
        this.ctx.textAlign = "center";
    }

    draw(grid, cursors, ownId) {
        const ctx = this.ctx;
        ctx.fillStyle = fieldColor;
        ctx.fillRect(0, 0, this.canvas.width, this.canvas.height);

        for (let index = 0; index < grid.length; index++) {
            const glyph = grid[index];
            if (!Object.hasOwn(glyphColors, glyph)) continue;
            this.drawGlyph(glyph, index % this.width, Math.floor(index / this.width), glyphColors[glyph]);
        }

        let ownCursor;
        for (const cursor of cursors) {
            if (cursor.id === ownId) ownCursor = cursor;
            else this.drawCursor(cursor, peerColors[cursor.id % peerColors.length]);
        }
        // Keep the local cursor visible when several players use the same cell.
        if (ownCursor) this.drawCursor(ownCursor, "#ffc87f");
    }

    drawGlyph(glyph, x, y, color) {
        this.ctx.fillStyle = color;
        this.ctx.fillText(glyph, (x + 0.5) * this.cellWidth, (y + 0.5) * this.cellHeight);
    }

    drawCursor(cursor, color) {
        const x = Math.floor(cursor.x);
        const y = Math.floor(cursor.y);
        this.ctx.fillStyle = fieldColor;
        this.ctx.fillRect(x * this.cellWidth, y * this.cellHeight, this.cellWidth, this.cellHeight);
        this.drawGlyph("+", x, y, color);
    }

    screenToGrid(mouseX, mouseY) {
        const rect = this.canvas.getBoundingClientRect();
        if (rect.width === 0 || rect.height === 0 || mouseX < rect.left || mouseY < rect.top ||
            mouseX >= rect.right || mouseY >= rect.bottom) return null;
        return {
            x: Math.min(this.width - 0.001, (mouseX - rect.left) * this.width / rect.width),
            y: Math.min(this.height - 0.001, (mouseY - rect.top) * this.height / rect.height)
        };
    }
}

const canvas = document.getElementById("canvas");
const connection = document.getElementById("connection");
const placeholder = document.getElementById("placeholder");
const dimensions = document.getElementById("dimensions");
const particles = document.getElementById("particles");
const players = document.getElementById("players");
const number = new Intl.NumberFormat("en-EN");
const frameInterval = 1000 / 30;
let renderer;
let session;
let pointer;

function trackPointer(event) {
    if (event.isPrimary) pointer = { id: event.pointerId, x: event.clientX, y: event.clientY };
}

function clearPointer(event) {
    if (pointer?.id === event.pointerId) pointer = undefined;
}

canvas.addEventListener("pointerdown", trackPointer);
canvas.addEventListener("pointermove", trackPointer);
canvas.addEventListener("pointerleave", clearPointer);
canvas.addEventListener("pointercancel", clearPointer);
canvas.addEventListener("pointerup", (event) => {
    if (event.pointerType !== "mouse") clearPointer(event);
});
window.addEventListener("blur", () => { pointer = undefined; });
document.addEventListener("visibilitychange", () => {
    if (document.hidden) pointer = undefined;
});

function setStatus(text, state) {
    if (connection.textContent !== text) connection.textContent = text;
    connection.dataset.state = state;
}

function post(path, body) {
    return fetch(path, { method: "POST", body, signal: AbortSignal.timeout(2500) });
}

async function update() {
    const started = performance.now();
    let retryDelay = 0;
    try {
        if (!session) {
            const response = await post("/api/join");
            if (response.status === 503) {
                setStatus("World full", "waiting");
                retryDelay = 2000;
                return;
            }
            if (!response.ok) throw new Error("Cannot join world");
            session = await response.json();
        }

        const cursor = pointer && renderer?.screenToGrid(pointer.x, pointer.y);
        const input = cursor ? `${cursor.x.toFixed(3)} ${cursor.y.toFixed(3)}` : "-";
        const response = await post("/api/frame", `${session.token} ${input}`);
        if (response.status === 404) {
            session = undefined;
            setStatus("Reconnecting…", "waiting");
            return;
        }
        if (!response.ok) throw new Error("Cannot receive world frame");
        const frame = await response.json();
        if (!renderer || renderer.width !== frame.width || renderer.height !== frame.height) {
            renderer = new AsciiRenderer(canvas, frame.width, frame.height);
            dimensions.textContent = `${frame.width} × ${frame.height}`;
            placeholder.hidden = true;
            canvas.hidden = false;
        }
        renderer.draw(frame.cells, frame.cursors, session.id);
        particles.textContent = number.format(frame.particles);
        players.textContent = number.format(frame.online);
        setStatus("Online", "online");
    } catch {
        setStatus("Connection lost, reconnecting…", "waiting");
        retryDelay = 800;
    } finally {
        // Keep at most one request in flight; slow responses cannot pile up.
        const remaining = frameInterval - (performance.now() - started);
        setTimeout(update, Math.max(retryDelay, remaining, document.hidden ? 1000 : 0));
    }
}

update();
