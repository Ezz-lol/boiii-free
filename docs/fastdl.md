# FastDL

FastDL lets players download your server's mod or custom map straight from your
own web server, so it doesn't need to be on the Steam Workshop.

FastDL is optional and needs a web server. Without it, players get mods and maps
from the Workshop, so your server has to run exactly the Workshop version.

## Server config

```cfg
set sv_wwwBaseURL "http://your-ip-or-domain:8080/"
set sv_wwwDownload "1"
```

Use an address players can reach. `127.0.0.1` only works for players on the same
PC as the server.

## Make the manifest

Start the server with your mod or map loaded, then type this in the server
console:

```
fastdl_manifest
```

It writes a `manifest.json` into the mod folder and the custom map folder. It
lists every file with its size and hash, so players only download the files that
changed. The manifest is only used by FastDL, the Workshop doesn't need it.

Run it again and re-upload the folder every time you change the files. An old
manifest still describes the old files, so players would download those and
still not match your server.

## Upload

Put the folders on your web server like this:

```
<sv_wwwBaseURL>/mods/<mod folder>/manifest.json
<sv_wwwBaseURL>/mods/<mod folder>/zone/...
<sv_wwwBaseURL>/usermaps/<map name>/manifest.json
<sv_wwwBaseURL>/usermaps/<map name>/zone/...
```

The folder names must match the mod and map names the server is running.

## What players see

- Missing mod or map: they're asked to download it, then asked to reconnect.
- Different copy than your server: they're asked to download your server's
  version. Only the changed files are downloaded.
- No FastDL or no manifest on your web server: they get the Workshop download
  instead. If they already have the latest Workshop version and your server runs
  a different one, they're told the server owner needs to upload it to the
  Workshop.
