# Kodi-Compatible NFO XML Schema Specification (v1)

> Used by `libs/MediaCore/NfoCodec.{h,cpp}`. Changes to supported tags or XML structure must update this specification in the same change.

## 1. Overview & Security Bounds

`tinyFileManager` reads and writes UTF-8 XML `.nfo` sidecars compatible with **Kodi**, **Jellyfin**, **Plex**, and **Emby**.

- **Encoding:** UTF-8 (`<?xml version="1.0" encoding="UTF-8" standalone="yes"?>`).
- **Max Payload Size:** `4 MiB` (`4,194,304` bytes). Larger inputs are rejected.
- **Max Element Nesting Depth:** `32` levels. Deeper trees are rejected.
- **DTD / Entities:** `<!DOCTYPE` and `<!ENTITY` declarations are strictly rejected (prevents XXE and entity-expansion DoS).
- **Standard Entities Supported:** `&amp;`, `&lt;`, `&gt;`, `&quot;`, `&apos;`, and decimal/hex character references (`&#...;`, `&#x...;`).

---

## 2. Movie NFO (`movie.nfo` / `<movie>.nfo`)

Root element: `<movie>`

| Element | Type / Format | Required | Notes |
| :--- | :--- | :--- | :--- |
| `<title>` | String | Yes | Display title |
| `<originaltitle>` | String | No | Original-language title |
| `<sorttitle>` | String | No | Lexicographical sort key |
| `<year>` | `uint16` `[1888, 2150]` | No | Release year |
| `<tagline>` | String | No | Short tagline |
| `<plot>` | String | No | Full synopsis |
| `<runtime>` | `uint16` minutes | No | Runtime in minutes |
| `<rating>` | Float `[0.0, 10.0]` | No | Legacy primary rating |
| `<ratings><rating name="..." default="true"><value>...</value><votes>...</votes></rating></ratings>` | Nested | No | Multi-provider ratings (`imdb`, `tmdb`) |
| `<uniqueid type="tmdb\|imdb\|tvdb" default="true">...</uniqueid>` | String + attrs | No | External provider identifiers |
| `<genre>` | Repeatable String | No | One tag per genre |
| `<tag>` | Repeatable String | No | Custom user/library tags |
| `<director>` | Repeatable String | No | Director names |
| `<actor><name>...</name><role>...</role><thumb>...</thumb></actor>` | Repeatable Nested | No | Cast entries |
| `<set><name>...</name><overview>...</overview></set>` | Nested | No | Movie set membership |
| `<playcount>` / `<watched>` | `uint32` / `true\|false` | No | Watched status |
| `<fileinfo><streamdetails>` | Nested | No | Probed `<video>` (`codec`, `width`, `height`, `durationinseconds`, `hdrtype`, `bitdepth`), `<audio>` (`codec`, `language`, `channels`), and `<subtitle>` (`language`, `codec`) |

---

## 3. TV Show NFO (`tvshow.nfo`)

Root element: `<tvshow>`

| Element | Type / Format | Required | Notes |
| :--- | :--- | :--- | :--- |
| `<title>` | String | Yes | Series title |
| `<originaltitle>` | String | No | Original title |
| `<year>` | `uint16` `[1888, 2150]` | No | Premiere year |
| `<plot>` | String | No | Series overview |
| `<status>` | String | No | e.g. `Continuing`, `Ended` |
| `<uniqueid type="tvdb\|tmdb\|imdb">...</uniqueid>` | String + attrs | No | External provider IDs |
| `<fileinfo><streamdetails>` | Nested | No | Optional probed `<video>`, `<audio>`, and `<subtitle>` tracks |
| `<genre>` | Repeatable String | No | Series genres |
| `<actor><name>...</name><role>...</role></actor>` | Repeatable Nested | No | Series cast |

---

## 4. Episode NFO (`<episode>.nfo`)

Root element: `<episodedetails>`

| Element | Type / Format | Required | Notes |
| :--- | :--- | :--- | :--- |
| `<title>` | String | Yes | Episode title |
| `<season>` | `uint16` | Yes | Season number (`0` = Specials) |
| `<episode>` | `uint16` | Yes | Episode number |
| `<aired>` | String (`YYYY-MM-DD`) | No | Original air date |
| `<plot>` | String | No | Episode synopsis |
| `<rating>` | Float `[0.0, 10.0]` | No | Episode rating |
| `<uniqueid type="tvdb\|tmdb\|imdb">...</uniqueid>` | String + attrs | No | External provider IDs |
| `<fileinfo><streamdetails>` | Nested | No | Optional probed `<video>`, `<audio>`, and `<subtitle>` tracks |

---

## 5. Music NFO (`artist.nfo` & `album.nfo`)

### Artist NFO (`artist.nfo`, root `<artist>`)

| Element | Type / Format | Required | Notes |
| :--- | :--- | :--- | :--- |
| `<name>` | String | Yes | Artist display name |
| `<sortname>` | String | No | Lexicographical sort key |
| `<musicBrainzArtistID>` / `<uniqueid type="musicbrainz">` | String | No | MusicBrainz artist UUID |
| `<genre>` | Repeatable String | No | Musical genres |
| `<biography>` | String | No | Artist biography |

### Album NFO (`album.nfo`, root `<album>`)

| Element | Type / Format | Required | Notes |
| :--- | :--- | :--- | :--- |
| `<title>` | String | Yes | Album title |
| `<artist>` | String | No | Album artist name |
| `<year>` | `uint16` `[1888, 2150]` | No | Release year |
| `<review>` | String | No | Album review/overview |
| `<genre>` | Repeatable String | No | Album genres |
| `<musicBrainzAlbumID>` / `<uniqueid type="musicbrainz">` | String | No | MusicBrainz release ID |
| `<track><position>...</position><title>...</title><duration>...</duration></track>` | Repeatable Nested | No | Ordered song tracklist |
