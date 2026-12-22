// esp32pager by Hardcore Corey Harding
// POCSAG encoder page (FMO style, Chinese-aware)
// 模板变量（esp32pager.ino 的 "/" 处理器里替换）:
//   {{MSG}} {{CAP}} {{BAUD_512/1200/2400}}
//   {{MODEL_NUMERIC/ENGLISH/CHINESE}} {{INVERTED}} {{REPEAT}}
// 表单 GET /pocsag?msg=&cap=&baud=&model=&inverted=1&repeat=
// 型号(model): numeric=数字型(fc0,dt1) english=英文型(fc3,dt0) chinese=中文型(fc3,dt3)
const char pocsag_index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>POCSAG 编码器</title>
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
  .card{border:2px solid var(--color-border);border-radius:5px;margin:8px 0;padding:10px;background:#f1f1f1;}
  .card label{display:block;font-size:var(--font-size-label);font-weight:500;color:var(--color-selected-forground);margin:4px 0 6px;padding:0 5px;}
  .card .hint{font-size:var(--font-size-small-label);font-weight:400;color:var(--color-forground);padding:8px 5px 2px;}
  input[type=text],input[type=number],select{
    width:100%;box-sizing:border-box;font-size:var(--font-size-small-label);
    color:var(--color-selected-forground);border:2px solid var(--color-border);
    border-radius:5px;padding:8px;background:var(--color-normal);
  }
  input:focus,select:focus{outline:none;border-color:var(--color-selected-background);}
  input[type=checkbox]{width:22px;height:22px;flex-shrink:0;accent-color:var(--color-selected-background);}
  .check-row{display:flex;align-items:center;gap:10px;}
  .check-row label{margin:0;padding:0;font-size:var(--font-size-label);}
  .btn{
    display:inline-flex;justify-content:center;align-items:center;
    box-sizing:border-box;          /* width:100% + padding + border 不再溢出 */
    background:var(--color-normal);color:var(--color-selected-forground);
    font-size:var(--font-size-label);font-weight:500;
    border:2px solid var(--color-border);border-radius:5px;
    padding:10px 20px;cursor:pointer;text-decoration:none;user-select:none;
  }
  .btn:hover{background:var(--color-selected-background);color:var(--color-selected-forground);}
  .btn:active{background:var(--color-selected-forground);color:var(--color-selected-background);}
  .btn.full{width:100%;}
  </style>
</head>
<body>
  <div class="container">
    <header>POCSAG 编码器</header>

    <form action="/pocsag" method="GET">
      <div class="card">
        <label for="msg">消息（支持数字 / 字母 / 中文）</label>
        <input type="text" id="msg" name="msg" value="{{MSG}}" placeholder="例如 13800138000">
      </div>

      <div class="card">
        <label for="cap">地址码 (Capcode)</label>
        <input type="number" id="cap" name="cap" min="0" max="2097151" step="1" value="{{CAP}}">
      </div>

      <div class="card">
        <label for="baud">波特率</label>
        <select id="baud" name="baud">
          <option value="512"  {{BAUD_512}}>512 bps</option>
          <option value="1200" {{BAUD_1200}}>1200 bps</option>
          <option value="2400" {{BAUD_2400}}>2400 bps</option>
        </select>
      </div>

      <div class="card">
        <label for="model">型号</label>
        <select id="model" name="model">
          <option value="numeric" {{MODEL_NUMERIC}}>数字型 (4 位数字, 功能码 0)</option>
          <option value="english" {{MODEL_ENGLISH}}>英文型 (7 位 ASCII, 功能码 3)</option>
          <option value="chinese" {{MODEL_CHINESE}}>中文型 (GB2312 + SO/SI, 功能码 3)</option>
        </select>
      </div>

      <div class="card check-row">
        <input type="checkbox" id="inverted" name="inverted" value="1" {{INVERTED}}>
        <label for="inverted">反相</label>
      </div>

      <div class="card">
        <label for="repeat">重复次数</label>
        <input type="number" id="repeat" name="repeat" value="{{REPEAT}}" min="1" max="3">
      </div>

      <div class="card">
        <button class="btn full" type="submit">发送 POCSAG</button>
        <div class="hint">先选型号（数字型 / 英文型 / 中文型），再输入消息内容即可 —— 编码方式和功能码自动对应。重复次数最多 3 次。</div>
      </div>
    </form>

    <div class="card">
      <a class="btn full" href="/upgrade">固件升级 (OTA)</a>
    </div>
  </div>
</body>
</html>
)rawliteral";
