<script lang="ts">
  import { onMount } from 'svelte';
  import { device } from '../lib/device.svelte';
  import { dav } from '../lib/webdav.svelte';
  import { toast } from '../lib/ui.svelte';

  let url = $state('');
  let user = $state('');
  let password = $state('');
  let folder = $state('');
  let auto = $state(false);
  let saved = $state('');
  let pending = $state(true);
  let locked = $state(true);
  let error = $state('');
  const identity = $derived(`${url}\n${user}`);
  const last = $derived(device.dav?.last);

  // --- WiFi
  type Wifi = {
    connected: boolean; ssid: string; ip: string; rssi: number;
    ap: boolean; ap_ssid: string; ap_ip: string; saved: boolean; env_ssid: string;
  };
  type Net = { ssid: string; rssi: number; auth: number };
  let wifi = $state<Wifi | null>(null);
  let nets = $state<Net[]>([]);
  let pick = $state('');
  let pw = $state('');
  let scanning = $state(false);
  let saving = $state(false);
  let wifiErr = $state('');
  let wifiMsg = $state('');

  async function loadWifi() {
    try {
      wifi = await (await fetch('/api/wifi', { cache: 'no-store' })).json();
    } catch (e) {
      wifiErr = (e as Error).message;
    }
  }

  async function scan() {
    scanning = true;
    wifiErr = '';
    nets = [];
    try {
      const r = await (await fetch('/api/wifi/scan', { cache: 'no-store' })).json();
      nets = (r.networks ?? r).filter((n: Net) => n.ssid);
      if (!nets.length) wifiErr = 'No networks found (or the scan failed)';
    } catch (e) {
      wifiErr = (e as Error).message;
    } finally {
      scanning = false;
    }
  }

  async function saveWifi() {
    if (!pick || saving) return;
    saving = true;
    wifiErr = '';
    wifiMsg = '';
    try {
      const r = await fetch('/api/wifi', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ ssid: pick, password: pw }),
      });
      if (!r.ok) throw new Error(`HTTP ${r.status}`);
      wifiMsg = `Saved. Connecting to ${pick}…`;
      pw = '';
      toast('WiFi settings saved', 'ok');
      // the board drops the access point once it is on the new network
      for (let i = 0; i < 12; i++) {
        await new Promise(r => setTimeout(r, 2000));
        await loadWifi();
        if (wifi?.connected && wifi.ssid === pick) {
          wifiMsg = `Connected to ${pick} · ${wifi.ip}`;
          break;
        }
      }
    } catch (e) {
      wifiErr = (e as Error).message;
    } finally {
      saving = false;
    }
  }

  async function forgetWifi() {
    saving = true;
    try {
      await fetch('/api/wifi/forget', { method: 'POST' });
      await loadWifi();
      wifiMsg = 'Saved network removed: the board uses the network from .env again';
    } finally {
      saving = false;
    }
  }

  function strength(rssi: number) {
    return rssi > -55 ? 4 : rssi > -67 ? 3 : rssi > -78 ? 2 : 1;
  }

  function load() {
    pending = true;
    error = '';
    dav().then(text => {
      const [u, login, path, flag, managed] = text.split('\n');
      locked = managed === '1';
      url = u;
      user = login;
      folder = path;
      auto = flag === '1';
      saved = u ? `${u}\n${login}` : '';
    }).catch(e => error = e.message).finally(() => pending = false);
  }
  onMount(() => {
    load();
    void loadWifi();
  });

  async function save(clear = false) {
    if (locked || pending) return;
    pending = true;
    error = '';
    try {
      await dav('', clear ? 'clear' : [url, user, password, folder, Number(auto)].join('\n'));
      password = '';
      if (clear) {
        url = user = folder = saved = '';
        auto = false;
      } else saved = identity;
      toast(clear ? 'WebDAV disconnected' : 'WebDAV settings saved', 'ok');
    } catch (e) {
      error = (e as Error).message;
    } finally {
      pending = false;
    }
  }
</script>

<h1>Settings</h1>

<section class="card wifi">
  <h2>WiFi network</h2>
  {#if wifi}
    <p class="state">
      {#if wifi.connected}
        <span class="dot ok"></span>Connected to <b>{wifi.ssid}</b> · {wifi.ip}
      {:else}
        <span class="dot bad"></span>Not connected
        {#if wifi.ap}<span class="muted">· setup access point <b>{wifi.ap_ssid}</b> at {wifi.ap_ip}</span>{/if}
      {/if}
    </p>
    {#if wifi.ap}
      <p class="small muted">Connect a phone or computer to <b>{wifi.ap_ssid}</b> and open
        <b>http://{wifi.ap_ip}/</b> to pick a network. The access point closes itself once the
        board is back on a home network.</p>
    {/if}
    <p class="small muted">Saved: {wifi.saved ? 'on the board' : `.env (${wifi.env_ssid || 'none'})`}. 2.4 GHz networks only.</p>
  {:else}
    <p class="small muted">Reading the network state…</p>
  {/if}
  <div class="row">
    <button class="btn" type="button" disabled={scanning} onclick={scan}>
      {scanning ? 'Scanning…' : 'Scan for networks'}
    </button>
    {#if wifi?.saved}
      <button class="btn danger" type="button" disabled={saving} onclick={forgetWifi}>Use .env network</button>
    {/if}
  </div>
  {#if nets.length}
    <ul class="nets">
      {#each nets as n (n.ssid)}
        <li>
          <button class="net" class:on={pick === n.ssid} type="button" onclick={() => (pick = n.ssid)}>
            <span class="bars" aria-label={`${n.rssi} dBm`}>
              {#each [1, 2, 3, 4] as b}<i class:on={b <= strength(n.rssi)}></i>{/each}
            </span>
            <span class="name">{n.ssid}</span>
            {#if n.auth !== 0}<span class="lock">locked</span>{/if}
          </button>
        </li>
      {/each}
    </ul>
  {/if}
  <fieldset disabled={saving}>
    <label>Network<input bind:value={pick} placeholder="TP" autocomplete="off" /></label>
    <label>Password<input type="password" bind:value={pw} autocomplete="new-password"
      placeholder={pick && pick === wifi?.ssid ? 'Leave blank to keep the saved password' : ''} /></label>
    <div class="row">
      <button class="btn primary" type="button" disabled={!pick || saving} onclick={saveWifi}>
        {saving ? 'Saving…' : 'Save and connect'}
      </button>
    </div>
  </fieldset>
  {#if wifiMsg}<p class="ok">{wifiMsg}</p>{/if}
  {#if wifiErr}<p class="err">{wifiErr}</p>{/if}
</section>
<form class="card" onsubmit={e => { e.preventDefault(); void save(); }}>
  <h2>WebDAV uploads</h2>
  {#if locked && !pending && !error}
    <p class="small">Managed by environment variables. {saved ? 'Edit .env and rebuild to change these settings.' : 'Invalid or incomplete WebDAV settings. Check .env and rebuild.'}</p>
  {:else if !locked}
    <p class="small muted">Copy the WebDAV URL from Nextcloud Files settings. Use an app password.
      Settings go over HTTP to the ESP32, so use a trusted network.</p>
  {/if}
  <fieldset disabled={pending || locked}>
    <label>WebDAV URL<input type="url" required bind:value={url} placeholder="https://cloud.example.com/remote.php/dav/files/alex/" /></label>
    <label>Username<input required bind:value={user} autocomplete="off" /></label>
    <label>App password<input type="password" autocomplete="new-password" bind:value={password}
      required={saved !== identity} placeholder={locked && saved ? 'Configured in environment' : saved === identity ? 'Leave blank to keep saved password' : ''} /></label>
    <label>Upload folder<input bind:value={folder} placeholder="Scans" /></label>
    <p class="small muted">Use an existing folder, or leave empty for the WebDAV root.</p>
    <label class="row"><input type="checkbox" bind:checked={auto} /> Auto upload scans to WebDAV</label>
    <p class="small muted">Includes button and web scans. Keep this page open for 600 dpi scans.</p>
    <div class="row">
      <button class="btn primary" type="submit">Save</button>
      {#if saved}<button class="btn danger" type="button" onclick={() => save(true)}>Remove credentials</button>{/if}
    </div>
  </fieldset>
  {#if error}<p class="err">{error}</p>{/if}
  {#if error && locked && !pending}<button class="btn" type="button" onclick={load}>Retry</button>{/if}
  {#if device.dav?.busy}Uploading…
  {:else if last}<p>Last upload: {last < 0 ? 'connection failed' : last === 412 ? 'file already exists' : `HTTP ${last}`}</p>{/if}
</form>

<style>
  form, fieldset, label:not(.row) { display: grid; gap: 12px; min-width: 0; }
  form { max-width: 560px; padding: 20px; margin-top: 16px; }
  fieldset { border: 0; padding: 0; margin: 0; }
  fieldset:disabled { opacity: 0.6; }
  label:not(.row) { gap: 5px; }
  input:not([type=checkbox]) { min-width: 0; padding: 10px; font: inherit; color: inherit;
    background: transparent; border: 1px solid currentColor; border-radius: 8px; }

  section.wifi { max-width: 560px; padding: 20px; margin-top: 16px; display: grid; gap: 12px; }
  .state { margin: 0; display: flex; align-items: center; gap: 8px; flex-wrap: wrap; }
  .dot { width: 9px; height: 9px; border-radius: 50%; display: inline-block; }
  .dot.ok { background: #3ddc84; box-shadow: 0 0 0 3px #3ddc8433; }
  .dot.bad { background: #ff5252; box-shadow: 0 0 0 3px #ff525233; }
  .nets { list-style: none; margin: 0; padding: 0; display: grid; gap: 6px; max-height: 250px; overflow: auto; }
  .net { width: 100%; display: flex; align-items: center; gap: 10px; padding: 10px 12px; font: inherit; color: inherit;
    background: transparent; border: 1px solid #8884; border-radius: 8px; cursor: pointer; text-align: left;
    transition: background .15s ease, border-color .15s ease, transform .15s ease; }
  .net:hover { border-color: #8888; transform: translateX(2px); }
  .net.on { border-color: #4c9aff; background: #4c9aff1a; }
  .bars { display: inline-flex; align-items: flex-end; gap: 2px; height: 14px; }
  .bars i { width: 3px; background: #8884; border-radius: 1px; transition: background .15s ease; }
  .bars i:nth-child(1) { height: 4px; } .bars i:nth-child(2) { height: 7px; }
  .bars i:nth-child(3) { height: 10px; } .bars i:nth-child(4) { height: 14px; }
  .bars i.on { background: #3ddc84; }
  .name { flex: 1; min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .lock { font-size: 11px; opacity: .5; }
  .ok { color: #3ddc84; margin: 0; }
</style>
