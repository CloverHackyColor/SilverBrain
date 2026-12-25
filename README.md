# SilverBrain
This is crossplatform AI engine based on llama.cpp libraries with graphical UI. Our fork https://github.com/CloverHackyColor/llama.cpp is used, but master branch is not good, use silver-rx580 branch.
This branch have a compatibility layer for Polaris architecture.

## Download
git clone --recurse-submodule https://github.com/CloverHackyColor/SilverBrain.git

cd third_party/llama.cpp

git checkout silver-rx580

git pull

cd ../..

## To compile
* cmake --preset macos && cmake --build build 
* cmake --preset windows && cmake --build build 

## Requirements
Qt6 preferable, Qt5.15 is possible

## Hardware compatibility
It should work on x86_64 and Apple Silicon computers with AMD, Nvidia, Intel and Apple graphics. You should have as much RAM + VRAM as possible.
More memory - more smart models can be used and more fast answer you will get. For example 16Gb RAM without discrete graphics was tested.

# User Guide to the Interface

SilverBrain is a cross-platform AI chat engine that runs local GGUF models (via llama.cpp libraries) entirely on your machine. It is designed as a coding assistant that can also read and analyze large files in chunks and have access to internet.

The window is a two-column layout. The **left Settings panel** is organized into six groups:

- **Model prepare** — context size, GPU layers and model reload;
- **RAG (indexing)** — building and clearing the project index;
- **Generation** — speculation and sampling parameters;
- **Chat history** — save, load and clear the conversation.
- **Tools** - set some settings for tools. Currently for the tool "Web search"
- **Appearance** - choose a theme for the application Light, Dark or Auto. Auto will depends on the system settings

The **right column** is the chat itself: the top bar with the model path field, **Load model** and the status label, progress bars, the statistics line, the message list, and the bottom bar with the message input, 📎, **Start** and **Stop**.

---

## 1. Model path field + **Load model** + status label (top bar)

- **Purpose.** The input at the top of the chat column holds the path (or filename) of the GGUF model to run, e.g. `qwen2.5-coder-7b-instruct-q4_k_m.gguf`. The **Load model** button loads it into memory; the green **Model loaded** label confirms success.
- **How to use.** Paste or browse to a `.gguf` file and press **Load model**. Wait until the status turns to "Model loaded" before chatting.
- **Limitations.** Only GGUF models are supported. The model must fit in your RAM/VRAM at the chosen context size; changing any context-related setting requires reloading the model.
- **Connections.** Everything in the Settings panel (context size, GPU layers, speculation) applies to this model and takes effect on the next **Load model** / **Reload model after changes**. The statistics line under messages depends on which model and context size are loaded.

## 2. **Context size** (spinner, Model prepare group)

- **Purpose.** Sets the model's context window in tokens — how much conversation, attached files and indexed content the model can "see" at once.
- **How to use.** Set the desired number, then press **Reload model after changes** (item 4). Larger context = more files included, but more VRAM/RAM usage and slower prompt processing.
- **Limitations.** The context must be reallocated on model reload; values too large for your hardware will cause out-of-memory errors or very slow inference. The "Remaining: 7532 tokens" in statistics is counted against this value.
- **Connections.** Directly bounds the chat history, attachments (📎) and project index content sent to the model. Linked to **Reload model after changes** (item 4) and **Save / Load** (item 9).

## 3. **GPU layers** (slider, Model prepare group)

- **Purpose.** How many model layers are offloaded to the graphics card. More layers = faster inference.
- **How to use.** Push it up as long as the model fits into VRAM. The hint under the slider explains the trade-off: *Full GPU is fastest for text (~30–60 t/s) but may crash with images*.
- **Limitations.** Overloading VRAM causes crashes or heavy slowdowns; if the model doesn't fit, lower the value or reduce context size. The change takes effect on model reload.
- **Connections.** Closely tied to context size (both consume VRAM) and to **Reload model after changes** (item 4).

## 4. **Reload model after changes** (button, Model prepare group)

- **Purpose.** Reloads the loaded model so the new context size and GPU layers take effect — llama.cpp can only reallocate the context and re-schedule layers at load time.
- **How to use.** Change **Context size** or **GPU layers**, then press the button and wait until the status returns to "Model loaded".
- **Limitations.** Reload takes time (the model is re-read from disk); the button is disabled while the model is busy or loading. The conversation history is kept, but it must fit into the new context.
- **Connections.** Applies the settings from items 2–3. Automates the manual **Load model** step required after any context change.

## 5. **Index project** / **Clear index** (RAG group)

- **Purpose.** Builds a RAG (Retrieval-Augmented Generation) index over your project folder so the assistant can answer questions grounded in your actual code, not just the chat context. Clicking the button runs a two-stage pipeline: first an **embedding model** (e.g. `nomic-embed-text-v1.5-q8_0`) is loaded via a file dialog, then the project folder is selected and indexed with it.
- **How to use.**
  1. Click **Index project**. If no embedding model is loaded yet, a file dialog opens first — pick a GGUF embedding model. The status label shows *Embedding model loading...*, then *Embedding model loaded*. If the embedding model is already loaded, the folder dialog opens immediately — you can load it once and index multiple projects without reloading.
  2. In the folder dialog ("Choose project folder to index"), select your project — indexing starts automatically right after the selection.
  3. While indexing runs, the button text changes to **Indexing project...**, a progress bar below shows completion, and the status label streams the indexing status.
  4. When done, the label reads **Project index ready** — just ask questions about the codebase in the chat.
- **Limitations.** The embedding model is a separate GGUF file that must be on disk and consumes its own memory alongside the main model. The button is disabled while the main model is busy or loading, and while another indexing run is in progress (only one at a time). The index reflects the files as they were at indexing time — re-index after significant code changes. Retrieved chunks consume context tokens just like chat history. On indexing failure, the status label shows the reason in red (`Error: ...`).
- **Connections.** Pairs with **Clear index**: the first click changes its text to **Confirm clear?**, and you have 3 seconds to click again to actually delete the index — otherwise it reverts. If you skip confirmation, nothing is deleted. Depends on **Context size** (item 2): retrieved fragments must fit in the window together with the conversation. Uses the same status label and loading infrastructure as the main model (item 1); indexing status shows the project path with the middle elided.

## 6. **Speculation** (dropdown, Generation group)

- **Purpose.** Enables speculative decoding: the model drafts several tokens ahead and verifies them in one pass, speeding up generation.
- **How to use.** Pick a mode from the dropdown (N-gram drafts candidates from patterns already present in your own prompt/context — no second model needed). Applied on the next model load.
- **Limitations.** N-gram speculation helps most with repetitive, structured text (code, logs, templates) and gives little or no speedup on creative prose. Verified tokens keep the output identical to non-speculative generation.
- **Connections.** Interacts with context size and model loading; speed shown in the statistics line reflects whether speculation is working.

## 7. **Temperature** (slider, Generation group)

- **Purpose.** Controls randomness of generation: low values make answers deterministic and precise, high ones creative and varied.
- **How to use.** For coding/analysis keep it low (0.0–0.3). Raise it for brainstorming. Applies from the next generation on — no reload needed.
- **Limitations.** Too high a temperature degrades code correctness and factual accuracy.
- **Connections.** Combined with **Repeat penalty**, **Presence** and **Frequency** (item 8), which also shape token selection.

## 8. **Repeat penalty** / **Presence** / **Frequency** (sliders, Generation group)

- **Purpose.** Anti-repetition controls. Repeat penalty discounts tokens already used; Presence adds a flat penalty to any token that has appeared; Frequency penalizes tokens proportionally to how often they appeared.
- **How to use.** If the model loops or repeats phrases, raise repeat penalty (1.1–1.3 is typical). Presence and frequency at 0.00 are fine for code — leave them off unless needed.
- **Limitations.** Too much penalty makes the model avoid natural words and can break syntax or variable names.
- **Connections.** All three act together with temperature (item 7) at sampling time.

## 9. Chat history: **Save** / **Load** / **Clear** (Chat history group)

- **Purpose.** Save writes the current conversation to a JSON file on disk, Load restores a previously saved session, Clear wipes the chat view and the engine-side history.
- **How to use.** Press **Save** and choose a destination file (the dialog opens in the Documents folder by default); press **Load** to bring a session back; press **Clear** when switching to a new topic to free up context.
- **Limitations.** Clear cannot be undone — save first if the history matters. Loading a session saved with another model or context size is not guaranteed to work.
- **Connections.** Save/Load complement **Clear** (preserve the chat before wiping). The freed context is reflected in the statistics line (item 11).

## 10. Chat area

- **Purpose.** The main conversation view: user messages on the right (with a thumbnail preview of the attached image, if any), model replies on the left.
- **How to use.** Type in the bottom field and press **Start** (or Ctrl+Enter / Cmd+Enter). The small copy icon under a reply copies it to the clipboard.
- **Limitations.** Long chats consume context; once the window is full, older parts of the conversation fall out of the model's view (watch "Remaining" in statistics).
- **Connections.** Everything in the Settings panel affects what appears here; **Clear** (item 9) resets it.

## 11. Statistics line (🪄 *Statistics: Generated 523 tokens at 378.1 s | Average speed: 1.4 tokens/s | Remaining: 7532 tokens.*)

- **Purpose.** Real-time telemetry of the last generation. While the model is generating, the line above the chat shows *💭 Thinking... Generated: N tok. | Free: M | Speed: X t/s*; when the answer is finished, a statistics row with the totals is added to the chat.
- **How to use.** Read it passively; use "Remaining" as a signal to clear the chat (item 9), start a new session or enlarge the context (item 2).
- **Limitations.** Numbers reflect the last generation only, not averages across the whole session (except the "Average speed" field).
- **Connections.** Derived from context size (item 2) and model performance; speculation (item 6) and GPU offload (item 3) directly raise the tokens/s figure.

## 12. Message input, 📎 attach, **Start**, **Stop** (bottom bar)

- **Purpose.** The bottom bar is where you work: type your question, **📎** attaches an image for the model to analyze (a thumbnail preview appears in your message), **Start** submits it, **Stop** interrupts the current generation.
- **How to use.** Press **Start** or hit Ctrl+Enter / Cmd+Enter to send. Click **Stop** while the assistant is streaming a reply; generation stops immediately, and the partial answer stays in the chat. While generating, the input field is disabled until the answer finishes.
- **Limitations.** 📎 accepts images (PNG/JPG/JPEG/WEBP); attachments consume context tokens — oversized images may not fit at a small context size. Stop is only active during generation; it does not undo already generated tokens.
- **Connections.** 📎 pairs with **Index project** (item 5: one-off image vs. whole-project knowledge) and with chunked file reading (item 13: images vs. text files). **Stop** works together with **Start** — you can always halt an unwanted answer instead of waiting for it to finish. **Clear** for the conversation lives in the Chat history group (item 9).

## 13. Chunked file reading (built-in tool)

- **Purpose.** Lets the assistant read large local files directly from your disk without loading them into the context all at once. SilverBrain exposes a file-reading tool to the model: when you ask it to analyze a file, the model requests a chunk of the file by *path + offset + limit*, the app reads that piece from the filesystem and returns it as a tool result, and the model continues until it reaches the end of the file (`Info: end of file.`). This is the mechanism behind the "reading files in manageable chunks" capability you may see in the model's self-description.
- **How to use.**
  1. Mention a file path in your message — for example: *"Analyze C:\projects\app\main.cpp and explain what it does"*. No attachment is needed; the model itself decides to call the file-reading tool.
  2. The app reads the requested chunk and injects it back into the conversation in a formatted block (`📎 **File: name** (offset: ..., read: ... bytes)`), so you can see exactly what portion the model has seen.
  3. If the file is large, the model repeats the request with a growing offset, chunk by chunk, and then summarizes the whole file. You can steer the process: ask it to focus on a specific part, or explicitly request a range ("read from byte 10000").
- **Limitations.**
  - Chunk size is capped at **half of the current context size** (`limit = contextSize × 0.5`) — a single tool result can never overflow the window. This also means a larger **Context size** (item 2) allows bigger chunks and fewer round-trips per file.
  - Files are decoded as UTF-8; binary files (executables, archives, images) will appear as garbage sequences and are not meaningfully analyzable this way.
  - Reading happens in the tool loop: each chunk costs a model round-trip, so processing a huge file takes noticeably more time (and tokens) than chatting.
  - The model can only read files you explicitly point it to by path; it does not browse the filesystem on its own. If the file cannot be opened, the tool returns an error string that the model will relay to you.
  - Every chunk counts against the context window just like chat history — with a small context, long files may push earlier parts of the conversation out of the model's view.
  - The application assumed the file will be UTF-8 coded.
- **Connections.** Complements the **📎 attach** button (item 12): attaching is meant for images (and is passed directly as `imagePath`), while chunked reading is for text files of any size. Interacts with **Context size** (item 2) both through the chunk cap and through context budget. Works alongside **Index project** (item 5): the RAG index gives the model targeted fragments of your codebase, while chunked reading lets it examine a specific file in full. Generated chunks and tool results are visible in the **Chat area** (item 10) as formatted blocks — you can always audit what the model actually read.

## 14. Web search (`search_web`) and page reading (`fetch_url`)

- **Purpose.** Two tools give the model live internet access. `search_web` sends a query to the configured search engine and returns a list of titles, snippets and links; `fetch_url` downloads a page by URL and extracts its plain text. The active engine is configured in Settings from a preset list (SearXNG, DuckDuckGo Lite, Brave, Tavily, Wikipedia, Yandex Search API v2) or defined manually (URL template, method, headers, API key, response format).
- **How to use.** Include a trigger phrase in your message — *search the web*, *найди в интернете*, *погугли*, *что говорит интернет* for search; *открой ссылку*, *read page* for a URL. The corresponding tool instruction is injected into the context for that turn. The model calls `search_web(query, max_results)`; the app performs the request and injects formatted results, the model analyzes them and may call `search_web` again with a refined query, or `fetch_url(url, max_chars)` to read a promising page in full, before giving the final answer. To use Yandex, select the **Yandex Search API v2** preset and fill in the API key and **Folder ID** from your Yandex Cloud account.
- **Limitations.** Tools are offered to the model only if the user message contains one of the trigger phrases — if it doesn't, the tool isn't available for that turn. Requests time out after 15 seconds. Search results are truncated for context economy: title up to 100 characters, snippet up to 300. Without a configured engine, the model reports that search is unavailable. Yandex Search API v2 is a paid Yandex Cloud service — it requires an API key and a folder ID, and each request is billed. `fetch_url` strips scripts and styles and returns plain text; binary or script-only pages yield little meaning. Note that fetched page text is kept in history in full after the turn (unlike file chunks and search results, which are compacted to summaries), so very large pages can consume the context — keep `max_chars` modest.
- **Connections.** Runs in the same tool loop as chunked file reading (item 13): the tool result is appended as a separate message, a new assistant bubble is opened, and generation resumes. Consumes context just like chat history (item 2). In the chat area (item 10) you can see the raw result during the turn; after history compaction it is replaced by a one-line summary (`[Web search analyzed: '...', N results reviewed]`). The active engine is also shown in the injected instruction, so the model knows what it is searching with.

---

### Quick start

1. Point the top field to your `.gguf` model → **Load model**.
2. Leave temperature low (~0.2) for coding tasks.
3. Set GPU layers as high as your VRAM allows, then press **Reload model after changes**.
4. Use **Index project** once per codebase; ask questions in the chat.
5. Watch the statistics line — press **Clear** (Chat history) or raise context size when "Remaining" runs low.


---

### Acknowlegments 
@SergeySlice for the project

@engeldlgado, @thiensubs for the patches to llama.cpp project which made AMD Polaris is possible

@graydini, @andruwa13 for the speed optimization

The creators of llama.cpp project https://github.com/ggml-org/llama.cpp for the base of this project

The creators of different AIs that made vibe-coding be possible.
