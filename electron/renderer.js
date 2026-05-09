
// ════════════════════════════════════════════════════
// ── 初始化 marked（Markdown 渲染器）
// ════════════════════════════════════════════════════

const renderer = new marked.Renderer();

// ✅ 修复：使用新版 marked 的 token 对象签名，同时修复转义问题，去掉复制按钮
renderer.code = function({ text, lang, escaped }) {
    const language    = lang || "text";
    // ✅ 直接把原始 text 传给 hljs，不要手动转义
    const highlighted = hljs.getLanguage(language)
        ? hljs.highlight(text, { language }).value
        : hljs.highlightAuto(text).value;
    return `<pre><div class="code-header"><span>${language}</span></div><code class="hljs language-${language}">${highlighted}</code></pre>`;
};

marked.use({
    renderer,
    breaks: true,   // ✅ 把 setOptions 合并进来
    gfm:    true
});

// ════════════════════════════════════════════════════
// ── DOM 引用
// ════════════════════════════════════════════════════
const chat     = document.getElementById("chat");
const input    = document.getElementById("input");
const convList = document.getElementById("conv-list");
const sendBtn  = document.getElementById("send-btn");

// ════════════════════════════════════════════════════
// ── 常量
// ════════════════════════════════════════════════════
const DEFAULT_PARAMS = {
    temperature:        1.0,
    top_p:              1.0,
    frequency_penalty:  0.0,
    presence_penalty:   0.0,
    max_tokens:         4096
};
const PARAM_KEYS = [
    "temperature", "top_p",
    "frequency_penalty", "presence_penalty", "max_tokens"
];

// ════════════════════════════════════════════════════
// ── 本地存储
// ════════════════════════════════════════════════════
function loadStore() {
    const raw = localStorage.getItem("llm_chat_store");
    if (raw) return JSON.parse(raw);
    return {
        conversations: {},
        activeId:      null,
        systemPrompt:  "",
        modelParams:   { ...DEFAULT_PARAMS }
    };
}
function saveStore(s) {
    localStorage.setItem("llm_chat_store", JSON.stringify(s));
}

let store = loadStore();
if (store.systemPrompt === undefined) store.systemPrompt = "";
if (store.modelParams  === undefined) store.modelParams  = { ...DEFAULT_PARAMS };

// ════════════════════════════════════════════════════
// ── WebSocket
// ════════════════════════════════════════════════════
const ws = new WebSocket("ws://127.0.0.1:9000");

ws.onopen = () => {
    console.log("[WS] 已连接");
    if (store.systemPrompt)
        ws.send(JSON.stringify({ type: "set_system_prompt", prompt: store.systemPrompt }));
    ws.send(JSON.stringify({ type: "set_params", ...store.modelParams }));

    if (!store.activeId || !store.conversations[store.activeId]) {
        createNewConversation();
    } else {
        renderConvList();
        loadConversation(store.activeId);
    }
};
ws.onerror = (err) => console.error("[WS] 连接失败", err);

// ── 流式状态
let currentAiBubble      = null;  // 当前气泡 DOM（.msg-wrapper）
let currentAiText        = "";    // 累积纯文本（用于保存和复制）
let currentReasoningText = "";    // 累积思考内容
let isStreaming           = false;

ws.onmessage = (event) => {
    const data = JSON.parse(event.data);
    console.log("[WS] message received:", data.type);  // ← 加这行看看收到什么

    const ACK = ["new_chat_ok","restore_ok","system_prompt_ok","set_params_ok"];
    if (ACK.includes(data.type)) { console.log("[WS]", data.type); return; }

    if (data.type === "summary_updated") {
        const conv = store.conversations[store.activeId];
        if (conv) {
            conv.summary   = data.summary    || "";
            conv.shortTerm = data.short_term || [];
            saveStore(store);
        }
        return;
    }

    if (data.type === "reasoning" || data.type === "stream") {
        if (!currentAiBubble) {
            currentAiBubble = createAiBubble();
            currentAiText        = "";
            currentReasoningText = "";
        }
        const reasoningBlock   = currentAiBubble.querySelector(".reasoning-block");
        const reasoningContent = currentAiBubble.querySelector(".reasoning-content");
        const contentBlock     = currentAiBubble.querySelector(".content-block");

        if (data.type === "reasoning") {
            reasoningBlock.style.display = "block";
            reasoningBlock.open          = true;
            currentReasoningText        += data.delta;
            reasoningContent.innerText   = currentReasoningText;
        } else {
            reasoningBlock.open  = false;
            currentAiText       += data.delta;
            // 流式阶段用纯文本显示，done 后再渲染 Markdown
            contentBlock.innerText = currentAiText;
        }
        chat.scrollTop = chat.scrollHeight;

    } else if (data.type === "done") {
        console.log("[WS] done received, currentAiText length:", currentAiText.length);
        
        if (currentAiBubble) {
            const contentBlock = currentAiBubble.querySelector(".content-block");
            
            try {
                // ✅ 加 try/catch
                const parsed = marked.parse(currentAiText);
                console.log("[marked] 解析成功");
                contentBlock.innerHTML = parsed;
            } catch (e) {
                console.error("[marked] 解析失败:", e);
                // 回退显示纯文本
                contentBlock.innerText = currentAiText;
            }

            // 附加工具栏
            attachAiToolbar(currentAiBubble, currentAiText);

            // 保存到 store（保存渲染后 HTML）
            const wrapperHTML = currentAiBubble.outerHTML;
            saveMessageToStore("ai", currentAiText, wrapperHTML);
        }
        
        const conv = store.conversations[store.activeId];
        if (conv && currentAiText) {
            conv.shortTerm = conv.shortTerm || [];
            conv.shortTerm.push({ role: "assistant", content: currentAiText });
            saveStore(store);
        }
        
        currentAiBubble      = null;
        currentAiText        = "";
        currentReasoningText = "";
        setStreaming(false);
        console.log("[WS] done 处理完成");
    } else if (data.type === "error") {
        if (currentAiBubble) {
            currentAiBubble.querySelector(".content-block").innerText =
                "[错误] " + data.message;
        } else {
            addUserMessage("[错误] " + data.message);
        }
        currentAiBubble = null;
        setStreaming(false);
    }
};

// ════════════════════════════════════════════════════
// ── 流式状态管理（控制发送/中断按钮）
// ════════════════════════════════════════════════════
function setStreaming(v) {
    isStreaming = v;
    if (v) {
        sendBtn.textContent = "⏹ 中断";
        sendBtn.classList.add("abort");
    } else {
        sendBtn.textContent = "发送";
        sendBtn.classList.remove("abort");
    }
}

function handleSendBtn() {
    if (isStreaming) {
        // 中断
        ws.send(JSON.stringify({ type: "abort" }));
        // 不在这里 setStreaming(false)，等后端 done 回来再改
    } else {
        send();
    }
}

// ════════════════════════════════════════════════════
// ── 消息 DOM 构建
// ════════════════════════════════════════════════════

// 创建用户消息 wrapper
function addUserMessage(text) {
    const wrapper = document.createElement("div");
    wrapper.className = "msg-wrapper user";

    const bubble = document.createElement("div");
    bubble.className = "msg user";
    bubble.innerText = text;
    wrapper.appendChild(bubble);

    // 工具栏
    const toolbar = document.createElement("div");
    toolbar.className = "msg-toolbar";
    toolbar.innerHTML = `
        <button class="toolbar-btn danger" onclick="deleteMessage(this)">删除</button>
    `;
    wrapper.appendChild(toolbar);

    chat.appendChild(wrapper);
    chat.scrollTop = chat.scrollHeight;
    return wrapper;
}

// 创建 AI 气泡（流式阶段，空气泡）
function createAiBubble() {
    const wrapper = document.createElement("div");
    wrapper.className = "msg-wrapper ai";

    const bubble = document.createElement("div");
    bubble.className = "msg ai";
    bubble.innerHTML = `
        <details class="reasoning-block" style="display:none">
            <summary>思考过程</summary>
            <div class="reasoning-content"></div>
        </details>
        <div class="content-block"></div>
    `;
    wrapper.appendChild(bubble);
    chat.appendChild(wrapper);
    chat.scrollTop = chat.scrollHeight;
    return wrapper;
}

// 给 AI 气泡附加工具栏（done 后调用）
function attachAiToolbar(wrapper, plainText) {
    const toolbar = document.createElement("div");
    toolbar.className = "msg-toolbar";
    toolbar.innerHTML = `
        <button class="toolbar-btn danger" onclick="deleteMessage(this)">删除</button>
    `;
    wrapper.appendChild(toolbar);
}


// ── 删除单条消息（前端 + 后端 shortTerm 同步）────────
function deleteMessage(btn) {
    const wrapper = btn.closest(".msg-wrapper");
    const allWrappers = Array.from(chat.querySelectorAll(".msg-wrapper"));
    const idx = allWrappers.indexOf(wrapper);

    // 从 store.messages（UI 快照）中删除
    const conv = store.conversations[store.activeId];
    if (conv) {
        conv.messages.splice(idx, 1);

        // 重建 shortTerm：遍历剩余 UI 消息，匹配 role
        // 策略：把 conv.messages 里的 plainText 重新构建 shortTerm
        // 这里我们直接根据删除后的 messages 列表重建 shortTerm
        rebuildShortTermAndSync(conv);
        saveStore(store);
    }

    wrapper.remove();
}

// 删除消息后重建 shortTerm 并同步后端
function rebuildShortTermAndSync(conv) {
    // conv.messages 每项有 { role, html, plainText }
    // 只保留有 plainText 的条目（user 有，ai 有）
    const newShortTerm = conv.messages
        .filter(m => m.plainText)
        .map(m => ({ role: m.role === "ai" ? "assistant" : m.role, content: m.plainText }));

    conv.shortTerm = newShortTerm;

    if (ws.readyState === WebSocket.OPEN) {
        ws.send(JSON.stringify({
            type:       "restore",
            summary:    conv.summary || "",
            short_term: newShortTerm
        }));
    }
    console.log("[Memory] 删除消息后重建 shortTerm，共", newShortTerm.length, "条");
}

// ════════════════════════════════════════════════════
// ── 发送消息
// ════════════════════════════════════════════════════
function send() {
    const text = input.value.trim();
    if (!text) return;
    if (ws.readyState !== WebSocket.OPEN) { alert("后端未连接"); return; }
    if (!store.activeId) createNewConversation(false);

    addUserMessage(text);
    saveMessageToStore("user", text, text);  // user 的 plainText = text

    const conv = store.conversations[store.activeId];
    if (conv) {
        conv.shortTerm = conv.shortTerm || [];
        conv.shortTerm.push({ role: "user", content: text });
        saveStore(store);
    }

    input.value = "";
    setStreaming(true);
    ws.send(JSON.stringify({ type: "chat", message: text }));
}

// ════════════════════════════════════════════════════
// ── store 消息管理
// ════════════════════════════════════════════════════

// role: "user" | "ai"
// plainText: 纯文本（用于删除时重建 shortTerm）
// html: 保存用于恢复 UI（ai 是渲染后 HTML，user 是纯文本）
function saveMessageToStore(role, plainText, html) {
    const conv = store.conversations[store.activeId];
    if (!conv) return;
    conv.messages.push({ role, plainText, html });
    if (!conv.title && role === "user") {
        conv.title = plainText.substring(0, 30) || "新对话";
        renderConvList();
    }
    saveStore(store);
}

// ════════════════════════════════════════════════════
// ── 对话管理
// ════════════════════════════════════════════════════
function createNewConversation(sendReset = true) {
    const id = "conv_" + Date.now();
    store.conversations[id] = {
        id, title: "", messages: [], summary: "", shortTerm: []
    };
    store.activeId = id;
    saveStore(store);
    renderConvList();
    clearChatUI();
    if (sendReset && ws.readyState === WebSocket.OPEN)
        ws.send(JSON.stringify({ type: "new_chat" }));
}

function loadConversation(id) {
    store.activeId = id;
    saveStore(store);
    renderConvList();
    clearChatUI();

    const conv = store.conversations[id];
    if (!conv) return;

    for (const msg of conv.messages) {
        if (msg.role === "user") {
            addUserMessage(msg.plainText || msg.html || "");
        } else {
            // 恢复 AI 气泡
            const wrapper = document.createElement("div");
            wrapper.className = "msg-wrapper ai";
            // html 字段存的是完整 wrapper 的 outerHTML 或 bubble 的 innerHTML
            // 兼容旧格式（只有 html 字段）
            if (msg.html && msg.html.startsWith("<div")) {
                wrapper.innerHTML = msg.html; // 旧格式直接塞进来
            } else {
                const bubble = document.createElement("div");
                bubble.className = "msg ai";
                bubble.innerHTML = msg.html || "";
                wrapper.appendChild(bubble);
                attachAiToolbar(wrapper, msg.plainText || "");
            }
            chat.appendChild(wrapper);
        }
    }
    chat.scrollTop = chat.scrollHeight;

    if (ws.readyState === WebSocket.OPEN) {
        ws.send(JSON.stringify({
            type:       "restore",
            summary:    conv.summary    || "",
            short_term: conv.shortTerm  || []
        }));
    }
}

function deleteConversation(id, e) {
    e.stopPropagation();
    delete store.conversations[id];
    if (store.activeId === id) {
        const ids = Object.keys(store.conversations);
        if (ids.length > 0) {
            loadConversation(ids[0]);
        } else {
            store.activeId = null;
            saveStore(store);
            clearChatUI();
            renderConvList();
        }
    } else {
        saveStore(store);
        renderConvList();
    }
}

function clearChatUI() {
    chat.innerHTML       = "";
    currentAiBubble      = null;
    currentAiText        = "";
    currentReasoningText = "";
    setStreaming(false);
}

function renderConvList() {
    convList.innerHTML = "";
    const ids = Object.keys(store.conversations).sort().reverse();
    for (const id of ids) {
        const conv = store.conversations[id];
        const item = document.createElement("div");
        item.className = "conv-item" + (id === store.activeId ? " active" : "");
        item.innerHTML = `
            <span class="conv-title">${conv.title || "新对话"}</span>
            <button class="delete-btn" onclick="deleteConversation('${id}', event)">✕</button>
        `;
        item.onclick = () => { if (id !== store.activeId) loadConversation(id); };
        convList.appendChild(item);
    }
}

// ════════════════════════════════════════════════════
// ── 面板：通用
// ════════════════════════════════════════════════════
const memoryOverlay     = document.getElementById("memory-overlay");
const memoryStatus      = document.getElementById("memory-status");
const systemPromptInput = document.getElementById("system-prompt-input");
const summaryInput      = document.getElementById("summary-input");

function setMemoryStatus(msg, isError = false) {
    memoryStatus.textContent = msg;
    memoryStatus.className   = "memory-status" + (isError ? " error" : "");
}
function closeMemoryPanel() {
    memoryOverlay.classList.remove("active");
}

document.querySelectorAll(".memory-tab").forEach(tab => {
    tab.addEventListener("click", () => {
        document.querySelectorAll(".memory-tab").forEach(t => t.classList.remove("active"));
        tab.classList.add("active");
        document.querySelectorAll(".memory-tab-pane").forEach(p => p.classList.remove("active"));
        document.getElementById("tab-" + tab.dataset.tab).classList.add("active");
        setMemoryStatus("");
    });
});

// ════════════════════════════════════════════════════
// ── 面板：模型参数
// ════════════════════════════════════════════════════
function syncParamDisplay(key, value) {
    const isInt = key === "max_tokens";
    document.getElementById("val-" + key).textContent =
        isInt ? String(parseInt(value)) : Number(value).toFixed(2);
}
function loadParamsToUI() {
    for (const key of PARAM_KEYS) {
        const el = document.getElementById("param-" + key);
        if (el) { el.value = store.modelParams[key]; syncParamDisplay(key, store.modelParams[key]); }
    }
}
function readParamsFromUI() {
    const p = {};
    for (const key of PARAM_KEYS) {
        const el = document.getElementById("param-" + key);
        p[key] = key === "max_tokens"
            ? parseInt(el.value)
            : parseFloat(parseFloat(el.value).toFixed(2));
    }
    return p;
}

for (const key of PARAM_KEYS) {
    const el = document.getElementById("param-" + key);
    if (el) el.addEventListener("input", () => syncParamDisplay(key, el.value));
}

document.getElementById("reset-params-btn").addEventListener("click", () => {
    store.modelParams = { ...DEFAULT_PARAMS };
    loadParamsToUI();
    setMemoryStatus("已恢复默认值（点击「保存并应用」生效）");
});

// ════════════════════════════════════════════════════
// ── 面板：开关 & 保存
// ════════════════════════════════════════════════════
function openMemoryPanel() {
    systemPromptInput.value = store.systemPrompt || "";
    const conv = store.conversations[store.activeId];
    summaryInput.value = conv ? (conv.summary || "") : "";
    loadParamsToUI();

    document.querySelectorAll(".memory-tab").forEach(t => t.classList.remove("active"));
    document.querySelectorAll(".memory-tab-pane").forEach(p => p.classList.remove("active"));
    document.querySelector(".memory-tab[data-tab='system']").classList.add("active");
    document.getElementById("tab-system").classList.add("active");

    setMemoryStatus("");
    memoryOverlay.classList.add("active");
    systemPromptInput.focus();
}

function saveMemory() {
    const newSystemPrompt = systemPromptInput.value.trim();
    const newSummary      = summaryInput.value.trim();
    const newParams       = readParamsFromUI();
    let changed = false;

    if (newSystemPrompt !== (store.systemPrompt || "")) {
        store.systemPrompt = newSystemPrompt;
        saveStore(store);
        if (ws.readyState === WebSocket.OPEN)
            ws.send(JSON.stringify({ type: "set_system_prompt", prompt: newSystemPrompt }));
        changed = true;
    }

    const conv = store.conversations[store.activeId];
    if (conv && newSummary !== (conv.summary || "")) {
        conv.summary = newSummary;
        saveStore(store);
        if (ws.readyState === WebSocket.OPEN)
            ws.send(JSON.stringify({
                type: "restore", summary: newSummary, short_term: conv.shortTerm || []
            }));
        changed = true;
    }

    if (PARAM_KEYS.some(k => newParams[k] !== store.modelParams[k])) {
        store.modelParams = newParams;
        saveStore(store);
        if (ws.readyState === WebSocket.OPEN)
            ws.send(JSON.stringify({ type: "set_params", ...newParams }));
        changed = true;
    }

    if (changed) {
        setMemoryStatus("✓ 已保存并应用");
        setTimeout(() => closeMemoryPanel(), 1500);
    } else {
        setMemoryStatus("内容未变更，无需保存");
    }
}

// ════════════════════════════════════════════════════
// ── 事件绑定
// ════════════════════════════════════════════════════
document.getElementById("memory-btn").addEventListener("click", openMemoryPanel);
document.getElementById("memory-close-btn").addEventListener("click", closeMemoryPanel);
document.getElementById("memory-cancel-btn").addEventListener("click", closeMemoryPanel);
document.getElementById("memory-save-btn").addEventListener("click", saveMemory);

memoryOverlay.addEventListener("click", (e) => {
    if (e.target === memoryOverlay) closeMemoryPanel();
});
document.addEventListener("keydown", (e) => {
    if (e.key === "Escape" && memoryOverlay.classList.contains("active")) closeMemoryPanel();
});
document.getElementById("new-chat-btn").addEventListener("click", () => createNewConversation());
input.addEventListener("keydown", (e) => {
    if (e.key === "Enter" && !e.shiftKey) { e.preventDefault(); send(); }
});

// ════════════════════════════════════════════════════
// ── 初始化
// ════════════════════════════════════════════════════
renderConvList();