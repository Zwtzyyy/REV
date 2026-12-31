# Optional WebView2 on Windows x64

Use native controls for small utilities. Use an embedded WebView2 window when
HTML, CSS and JavaScript are worth the extra processes and memory. No local
HTTP server is required.

Install the Microsoft Edge WebView2 Runtime. Download the
[Microsoft WebView2 SDK](https://www.nuget.org/packages/Microsoft.Web.WebView2/1.0.4443.33)
and extract the NuGet archive as a ZIP. Set REV_WEBVIEW2_SDK to its
build/native directory, or extract the archive to target/wv in this checkout.
The compiler copies the x64 WebView2Loader.dll beside the output executable.
Keep the DLL alongside the application and review the SDK distribution terms.

```powershell
cargo build --release
target/release/rev.exe run tests/webview.rev
```

- Create a dedicated window with ui_window and pass its ID and trusted HTML
  to ui_web_open. The boolean reports controller creation and navigation
  submission. Send a ready message from JavaScript to signal page readiness.
- Use ui_web_next() on the UI thread instead of ui_poll(). This pumps Windows
  events until a string arrives or the window closes. It returns Option[str].
- In JavaScript use window.chrome.webview.postMessage("ready") and
  window.chrome.webview.addEventListener("message", e => console.log(e.data)).
  In REV use ui_web_send(text) to reply. Check its boolean return.
- One controller per process. Use self-contained HTML below 2 MiB. No embedded
  NULs. Up to 64 incoming strings of 64 KiB each queue before messages drop.
  Only the initial document can navigate. Popups are blocked. Remote subresources
  are not filtered, so use trusted content and validate all messages.
- Profiles persist in the current user's local application data directory.
  WebView2 is optional. Native applications without ui_web_* calls have no
  dependency on this SDK or loader.
