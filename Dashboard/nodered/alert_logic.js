function formatCsvRow(tsIso, data) {
    const p = data || {};
    return `${tsIso},${p.zone || ''},${p.sysState || ''},${p.reason || ''},${p.gasDelta ?? 0},${p.temp ?? 0},${p.hum ?? 0},${p.mode || ''}\n`;
}

function shouldSendTelegram(tracker, eventType, payload, nowMs, rateLimitMs = 15000) {
    const lastState = tracker.lastState || 'SAFE';
    const lastSentMs = tracker.lastSentMs || 0;
    const p = payload || {};

    if (eventType === 'ALERT') {
        const cur = p.sysState || 'SAFE';
        if (cur !== 'CRITICAL') {
            tracker.lastState = cur;
            return false;
        }
        if (lastState === 'CRITICAL' && nowMs - lastSentMs < rateLimitMs) {
            return false;
        }
        if (nowMs - lastSentMs < rateLimitMs && lastSentMs > 0) {
            return false;
        }
        tracker.lastState = 'CRITICAL';
        tracker.lastSentMs = nowMs;
        return true;
    }

    if (eventType === 'NODE_FAULT') {
        if (nowMs - lastSentMs < rateLimitMs && lastSentMs > 0) {
            return false;
        }
        tracker.lastSentMs = nowMs;
        return true;
    }

    return false;
}

function buildTelegramRequest(token, chatId, text) {
    return {
        method: 'POST',
        url: `https://api.telegram.org/bot${token}/sendMessage`,
        requestTimeout: 3000,
        headers: { 'Content-Type': 'application/json' },
        payload: {
            chat_id: chatId,
            text,
        },
    };
}

function buildCommandPayload(cmd, val = 1) {
    return {
        type: 'COMMAND',
        cmd,
        val,
    };
}

module.exports = {
    formatCsvRow,
    shouldSendTelegram,
    buildTelegramRequest,
    buildCommandPayload,
};
