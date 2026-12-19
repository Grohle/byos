// What ByOS for Windows needs from Windows, and whether it has it (About › Permissions).
//
//  - Wi-Fi: byos-cli finds HiBy players with a UDP broadcast (PROBE to port 7340) and reads their
//    UDP answers (ANNOUNCE) on the port it sent from (BYOS_CLI.md "devices"). Everything else is
//    a connection this computer opens (TCP 7340 to the HiBy, HTTPS to GitHub), which Windows
//    Firewall lets through. The answers come back from the HiBy's own address, so Windows treats
//    them as incoming traffic to ByOS's java.exe: they pass only through its short "answer to a
//    broadcast" allowance, which an inbound Block rule for that java.exe (what answering Cancel
//    to Windows' "allow access" question leaves behind) or a policy turns off. One inbound
//    Allow rule for ByOS's java.exe, UDP, private networks, local subnet only, settles it.
//  - The runner (node.exe) listens on 127.0.0.1 only, which Windows Firewall never filters: it
//    needs no rule, and none is made.
//  - USB: the bundled adb talks to the HiBy's ADB interface through WinUSB. Windows 10 and 11
//    bind their own winusb.inf to it ("ADB Device", USB class ff/42/01): no driver to install.
//    Google's USB driver does not list HiBy's vendor id (0x32BB), so it would not help.
//
// The page never names a program or a rule: the runner knows its own java.exe, and the
// elevated helper (ByOS.exe --firewall add) makes exactly one fixed rule.

export const RULE_NAME = 'ByOS - find HiBy players on this network';

// The firewall rules Windows has for one program, the network types, and the HiBy's USB
// interfaces, as one JSON object. Read-only: no administrator rights needed.
export function permissionsScript(javaPath) {
  const q = (s) => `'${String(s).replace(/'/g, "''")}'`;
  return [
    '$ErrorActionPreference = "SilentlyContinue"',
    `$java = ${q(javaPath)}`,
    // Windows Firewall's own COM object: a tenth of a second (Get-NetFirewallApplicationFilter takes 10 s)
    '$rules = @((New-Object -ComObject HNetCfg.FwPolicy2).Rules | Where-Object { $_.ApplicationName -and $_.ApplicationName -ieq $java } | ForEach-Object {',
    '  $p = $_.Profiles; $names = @(); if ($p -band 1) { $names += "Domain" }; if ($p -band 2) { $names += "Private" }; if ($p -band 4) { $names += "Public" }',
    '  [pscustomobject]@{ name = $_.Name; dir = $(if ($_.Direction -eq 1) { "Inbound" } else { "Outbound" }); action = $(if ($_.Action -eq 1) { "Allow" } else { "Block" }); profile = ($names -join ", "); enabled = "$($_.Enabled)" } })',
    '$nets = @(Get-NetConnectionProfile | ForEach-Object { [pscustomobject]@{ alias = $_.InterfaceAlias; category = "$($_.NetworkCategory)" } })',
    "$usb = @(Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -like 'USB\\VID_32BB*' } | ForEach-Object {",
    "  $c = (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName 'DEVPKEY_Device_CompatibleIds').Data",
    '  [pscustomobject]@{ id = $_.InstanceId; cls = "$($_.Class)"; status = "$($_.Status)"; service = "$($_.Service)"; problem = "$($_.Problem)"; compat = ($c -join ";") } })',
    '[Console]::OutputEncoding = [Text.Encoding]::UTF8',
    '[pscustomobject]@{ rules = $rules; nets = $nets; usb = $usb } | ConvertTo-Json -Depth 4 -Compress',
  ].join('\n');
}

const list = (v) => (Array.isArray(v) ? v : v && typeof v === 'object' ? [v] : []);

// The state the page shows, from the script's JSON (null: not asked, e.g. not Windows).
//   firewall: allowed | blocked | missing | unknown
//   network: private | public | none | unknown (the categories of the connected networks)
//   usb: ready | no_driver | storage_only | not_connected | unknown
export function permissionState(raw) {
  if (raw === null || raw === undefined) return { firewall: 'unknown', network: 'unknown', networks: [], usb: 'unknown' };
  let d;
  try { d = typeof raw === 'string' ? JSON.parse(raw) : raw; } catch { d = null; }
  if (!d || typeof d !== 'object') return { firewall: 'unknown', network: 'unknown', networks: [], usb: 'unknown' };
  const rules = list(d.rules).filter((r) => /^in/i.test(r?.dir ?? '') && String(r?.enabled ?? '') === 'True');
  // Windows applies a Block rule before any Allow rule
  const blocked = rules.some((r) => /^block/i.test(r.action ?? '') && /private|any|domain/i.test(r.profile ?? ''));
  const allowed = rules.some((r) => /^allow/i.test(r.action ?? '') && /private|any/i.test(r.profile ?? ''));
  const firewall = blocked ? 'blocked' : allowed ? 'allowed' : 'missing';
  const networks = list(d.nets).map((n) => ({ alias: String(n?.alias ?? ''), category: String(n?.category ?? '').toLowerCase() }))
    .filter((n) => n.alias);
  const network = !networks.length ? 'none'
    : networks.some((n) => n.category === 'private' || n.category === 'domainauthenticated') ? 'private' : 'public';
  const usbDevs = list(d.usb);
  // the ADB interface: USB class ff, subclass 42, protocol 01
  const adb = usbDevs.filter((u) => /Class_ff&SubClass_42&Prot_01/i.test(u?.compat ?? ''));
  let usb;
  if (!usbDevs.length) usb = 'not_connected';
  else if (adb.some((u) => /^ok$/i.test(u.status ?? '') && /winusb/i.test(u.service ?? ''))) usb = 'ready';
  else if (adb.length) usb = 'no_driver';
  else usb = 'storage_only';
  return { firewall, network, networks, usb };
}
