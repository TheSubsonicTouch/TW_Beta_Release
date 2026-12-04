# Ensures the StreetsOnline server is listening on https://localhost:443.
# Exits 0 when the server is up, 1 otherwise.
#
#   powershell -ExecutionPolicy Bypass -File start.ps1            local play
#   powershell -ExecutionPolicy Bypass -File start.ps1 -Public    host for friends
#
# -Public binds 0.0.0.0 (friends connect to this machine's LAN/IP address and
# point their own UserOptions.dat Environment at it) and opens the firewall
# port when allowed.
param([switch]$Public)

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$port = 443

function Test-Server {
    try {
        $c = New-Object System.Net.Sockets.TcpClient
        $c.Connect('127.0.0.1', $port)
        $c.Close()
        return $true
    } catch {
        return $false
    }
}

if (Test-Server) {
    Write-Host 'StreetsOnline server already running.'
    exit 0
}

$python = (Get-Command python -ErrorAction SilentlyContinue)
if (-not $python) {
    Write-Host 'Python was not found on PATH. Install Python 3.9+ and try again.'
    exit 1
}

# The client must point at the server; UserOptions.dat.orig keeps the original.
if ($Public) {
    $host = '0.0.0.0'
    $clientHost = Read-Host 'Address friends should use for Environment (this machine''s LAN IP, or leave blank for localhost)'
    if (-not $clientHost) { $clientHost = 'localhost' }
    try {
        New-NetFirewallRule -DisplayName 'StreetsOnline 443' -Direction Inbound -Protocol TCP -LocalPort $port -Action Allow -ErrorAction SilentlyContinue | Out-Null
    } catch {
        Write-Host 'Could not configure the firewall automatically; open TCP 443 by hand if friends cannot connect.'
    }
} else {
    $host = '127.0.0.1'
    $clientHost = 'localhost'
}
& $python.Source (Join-Path $here 'useroptions.py') set Environment $clientHost | Out-Null

$args = @((Join-Path $here 'server.py'), '--port', $port, '--host', $host)
Start-Process -FilePath $python.Source -ArgumentList $args -WorkingDirectory $here -WindowStyle Minimized

foreach ($i in 1..20) {
    Start-Sleep -Milliseconds 500
    if (Test-Server) {
        Write-Host ('StreetsOnline server started on https://%s:%d (client Environment=%s)' -f $host, $port, $clientHost)
        if ($Public) {
            Write-Host 'Friends: set Environment in their UserOptions.dat to the address you typed above, then start the game.'
        }
        exit 0
    }
}
Write-Host "The server did not start listening on port $port. Is another program using that port?"
exit 1