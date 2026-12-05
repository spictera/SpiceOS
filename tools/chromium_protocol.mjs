/* Minimal Chrome DevTools Protocol client shared by capture and rendering tools. */
export class Protocol {
    constructor(socket, timeout) {
        this.socket = socket; this.timeout = timeout; this.sequence = 0;
        this.pending = new Map(); this.waiters = new Set(); this.events = [];
        socket.addEventListener('message', event => {
            const message = JSON.parse(event.data);
            if (message.id) {
                const pending = this.pending.get(message.id);
                if (!pending) return;
                this.pending.delete(message.id); clearTimeout(pending.timer);
                if (message.error) pending.reject(new Error(`${pending.method}: ${message.error.message}`));
                else pending.resolve(message.result);
            } else {
                this.events.push(message);
                if (this.events.length > 256) this.events.shift();
                for (const waiter of this.waiters) {
                    if (waiter.match(message)) {
                        this.waiters.delete(waiter); clearTimeout(waiter.timer); waiter.resolve(message.params);
                    }
                }
            }
        });
        socket.addEventListener('close', () => {
            for (const item of [...this.pending.values(), ...this.waiters]) {
                clearTimeout(item.timer); item.reject(new Error('Chromium connection closed'));
            }
            this.pending.clear(); this.waiters.clear();
        });
    }
    send(method, params = {}, sessionId) {
        return new Promise((resolve, reject) => {
            const id = ++this.sequence;
            const timer = setTimeout(() => {this.pending.delete(id); reject(new Error(`Timed out: ${method}`));}, this.timeout);
            this.pending.set(id, {resolve, reject, timer, method});
            this.socket.send(JSON.stringify({id, method, params, ...(sessionId ? {sessionId} : {})}));
        });
    }
    event(match) {
        const previous = this.events.find(match);
        if (previous) return Promise.resolve(previous.params);
        return new Promise((resolve, reject) => {
            const waiter = {match, resolve, reject};
            waiter.timer = setTimeout(() => {this.waiters.delete(waiter); reject(new Error('Timed out waiting for page load'));}, this.timeout);
            this.waiters.add(waiter);
        });
    }
}

