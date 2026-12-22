// OTA upgrade page (FMO style), uses ElegantOTA backend (/ota/start, /ota/upload)
// 流程 (页面 JS): fetch('/ota/start') → POST FormData 'firmware' → /ota/upload
// 成功返回 200 "OK" 后设备重启；/ota/metadata 可查 fwu (运行中固件大小) 等。
const char ota_index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>固件升级</title>
  <style>
  :root{
    --font-size-title:28px;
    --font-size-label:20px;
    --font-size-small-label:16px;
    --color-forground:#676767;
    --color-background:#e5e5e5;
    --color-notification:#363636;
    --color-border:#5c5c5c;
    --color-normal:#FFFFFF;
    --color-error:#910000;
    --color-selected-background:#FF8800;
    --color-selected-forground:#000000;
  }
  html,body{margin:0;padding:0;font-family:'Arial',sans-serif;background:var(--color-background);}
  .container{max-width:900px;margin:0 auto;padding:20px 16px;}
  header{display:flex;align-items:center;padding:8px 20px 18px;font-size:var(--font-size-title);font-weight:400;color:var(--color-selected-forground);}
  .card{border:2px solid var(--color-border);border-radius:5px;margin:8px 0;padding:12px;background:#f1f1f1;}
  .card p{font-size:var(--font-size-small-label);color:var(--color-forground);margin:6px 5px 10px;}
  .card label{display:block;font-size:var(--font-size-label);font-weight:500;color:var(--color-selected-forground);margin:8px 0 6px;padding:0 5px;}
  input[type=file]{
    width:100%;box-sizing:border-box;font-size:var(--font-size-small-label);
    color:var(--color-selected-forground);border:2px solid var(--color-border);
    border-radius:5px;padding:8px;background:var(--color-normal);
  }
  .btn{
    display:inline-flex;justify-content:center;align-items:center;
    box-sizing:border-box;          /* width:100% + padding + border 不再溢出 */
    background:var(--color-normal);color:var(--color-selected-forground);
    font-size:var(--font-size-label);font-weight:500;
    border:2px solid var(--color-border);border-radius:5px;
    padding:10px 20px;cursor:pointer;text-decoration:none;user-select:none;margin:8px 4px 2px 0;
  }
  .btn:hover{background:var(--color-selected-background);color:var(--color-selected-forground);}
  .btn:active{background:var(--color-selected-forground);color:var(--color-selected-background);}
  .btn.full{width:100%;margin:0;}
  #status{font-size:var(--font-size-small-label);color:var(--color-notification);padding:8px 5px;}
  #status.err{color:var(--color-error);}
  </style>
</head>
<body>
  <div class="container">
    <header>固件升级 (OTA)</header>
    <div class="card">
      <p>选择固件文件（.bin），点击「开始升级」。升级期间请勿断电，成功后设备会自动重启。</p>
      <label for="file">固件文件 (.bin)</label>
      <input type="file" id="file" accept=".bin">
      <button class="btn" id="go" onclick="upgrade()">开始升级</button>
      <div id="status"></div>
    </div>
    <div class="card">
      <a class="btn full" href="/">返回 POCSAG 编码器</a>
    </div>
  </div>
  <script>
  async function upgrade() {
    const file = document.getElementById('file').files[0];
    const st = document.getElementById('status');
    const go = document.getElementById('go');
    if (!file) { st.className = 'err'; st.textContent = '请先选择固件文件。'; return; }
    st.className = ''; st.textContent = '正在准备...';
    go.disabled = true;
    try {
      const r = await fetch('/ota/start');
      if (r.status !== 200) { st.className = 'err'; st.textContent = '启动升级失败: ' + (await r.text()); go.disabled = false; return; }
      const fd = new FormData();
      fd.append('firmware', file);
      st.textContent = '正在上传并升级...（请勿断电）';
      const r2 = await fetch('/ota/upload', { method: 'POST', body: fd });
      if (r2.ok) {
        st.textContent = '升级成功，设备正在重启，3 秒后跳转...';
        setTimeout(() => { location.href = '/'; }, 3000);
      } else {
        st.className = 'err';
        st.textContent = '升级失败: ' + (await r2.text());
        go.disabled = false;
      }
    } catch(e) {
      st.className = 'err';
      st.textContent = '网络错误: ' + e;
      go.disabled = false;
    }
  }
  </script>
</body>
</html>
)rawliteral";
