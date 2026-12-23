"""Weather from Open-Meteo (owner's choice, 10 Dec): free, no key, no account.

Only the rough location in ~/.config/puffs/weather.json is sent (city-level
coordinates, two decimals at most) with the forecast fields we need; no
identifiers. The file stays on this Mac, out of git:

    {"city": "...", "lat": 00.00, "lon": -000.00, "timezone": "Area/City"}

fetch() returns the keychain's weather card (frame 'F'), a short summary for
home and Claude, or None when the forecast can't be reached.
"""
from __future__ import annotations

import datetime as dt
import json
import re
import urllib.parse
import urllib.request
from pathlib import Path

LOCATION_FILE = Path.home() / ".config" / "puffs" / "weather.json"
CONFIG_FILE = Path.home() / ".config" / "puffs" / "config.json"   # home_coords: the one home
ENDPOINT = "https://api.open-meteo.com/v1/forecast"
GEOCODE = "https://geocoding-api.open-meteo.com/v1/search"   # the same provider, no key

# WMO weather codes -> (the card's icon by day, words). Night swaps sun ->
# moon and partly -> partly_night; a sustained wind of WINDY_MPH or more with
# nothing falling shows the wind icon instead.
CODES = {
    0: ("sun", "Clear"), 1: ("sun", "Mostly Clear"), 2: ("partly", "Partly Cloudy"), 3: ("cloud", "Cloudy"),
    45: ("fog", "Fog"), 48: ("fog", "Freezing Fog"),
    51: ("drizzle", "Light Drizzle"), 53: ("drizzle", "Drizzle"), 55: ("drizzle", "Heavy Drizzle"),
    56: ("sleet", "Freezing Drizzle"), 57: ("sleet", "Freezing Drizzle"),
    61: ("rain", "Light Rain"), 63: ("rain", "Rain"), 65: ("heavy_rain", "Heavy Rain"),
    66: ("sleet", "Freezing Rain"), 67: ("sleet", "Freezing Rain"),
    71: ("snow", "Light Snow"), 73: ("snow", "Snow"), 75: ("snow", "Heavy Snow"), 77: ("snow", "Snow Grains"),
    80: ("rain", "Light Showers"), 81: ("rain", "Showers"), 82: ("heavy_rain", "Heavy Showers"),
    85: ("snow", "Snow Showers"), 86: ("snow", "Heavy Snow Showers"),
    95: ("storm", "Thunderstorm"), 96: ("storm", "Thunderstorm, Hail"), 99: ("storm", "Thunderstorm, Hail"),
}
ICONS = {"sun", "moon", "partly", "partly_night", "cloud", "fog", "drizzle", "rain", "heavy_rain",
         "sleet", "snow", "storm", "wind"}
NIGHT = {"sun": "moon", "partly": "partly_night"}
DRY = {"sun", "moon", "partly", "partly_night", "cloud"}
WINDY_MPH = 20
# home's poses know sun, cloud, rain, snow, storm and fog
HOME_KIND = {"moon": "sun", "partly": "cloud", "partly_night": "cloud", "wind": "cloud",
             "drizzle": "rain", "heavy_rain": "rain", "sleet": "rain"}


def home_coords(path: Path | None = None) -> tuple[float, float] | None:
    """config.json's home_coords [lat, lon]: the one home every feature uses (owner, 22 Dec 3:38 PM: hard-coded
    to home until Puffs can go other places). None when unset. Never logged."""
    try:
        c = json.loads((path or CONFIG_FILE).read_text()).get("home_coords")
        lat, lon = float(c[0]), float(c[1])
        return (lat, lon) if -90 <= lat <= 90 and -180 <= lon <= 180 and (lat or lon) else None
    except (OSError, ValueError, KeyError, TypeError, IndexError, AttributeError):
        return None


def location() -> dict | None:
    """Home for the forecast, two decimals: config.json's home_coords when set (weather.json then only names the
    city and time zone), else weather.json's own coordinates."""
    try:
        loc = json.loads(LOCATION_FILE.read_text())
    except (OSError, ValueError):
        loc = {}
    loc = loc if isinstance(loc, dict) else {}
    home = home_coords()
    try:
        lat, lon = home if home else (float(loc["lat"]), float(loc["lon"]))
        return {"city": str(loc.get("city", "") or ("Home" if home else "")), "lat": round(lat, 2),
                "lon": round(lon, 2), "timezone": str(loc.get("timezone", "auto"))}
    except (ValueError, KeyError, TypeError):
        return None


def code(c, day=True, wind=None) -> tuple[str, str]:
    """A WMO code (+ day or night, + wind in mph) -> (icon, words)."""
    try:
        kind, words = CODES.get(int(c), ("cloud", "Cloudy"))
    except (TypeError, ValueError):
        kind, words = "cloud", "Cloudy"
    if wind is not None and wind >= WINDY_MPH and kind in DRY:
        return "wind", "Windy"
    if not day:
        kind = NIGHT.get(kind, kind)
    return kind, words


def hour_label(t: dt.datetime) -> str:
    h = t.hour % 12 or 12
    return f"{h}{'AM' if t.hour < 12 else 'PM'}"


def local_now(tz: str) -> dt.datetime:
    """The time where the forecast is, without a zone (as Open-Meteo writes it)."""
    try:
        from zoneinfo import ZoneInfo
        return dt.datetime.now(ZoneInfo(tz)).replace(tzinfo=None)
    except Exception:
        return dt.datetime.now()


def build(data: dict, city: str, now: dt.datetime | None = None) -> dict:
    """Open-Meteo's JSON -> {"card": ..., "kind", "text", "spoken", "claude"}.
    The hours start at the current hour and the days at today, by `now` (the
    local time there; Open-Meteo's lists start at midnight)."""
    cur = data["current"]
    now = now or dt.datetime.fromisoformat(cur["time"])
    temp = round(cur["temperature_2m"])
    kind, cond = code(cur["weather_code"], bool(cur.get("is_day", 1)), cur.get("wind_speed_10m"))
    hourly = data["hourly"]
    times = [dt.datetime.fromisoformat(t) for t in hourly["time"]]
    hour = now.replace(minute=0, second=0, microsecond=0)
    start = next((i for i, t in enumerate(times) if t >= hour), 0)
    hours = []
    is_day = hourly.get("is_day") or [1] * len(times)
    winds = hourly.get("wind_speed_10m") or [None] * len(times)
    for i in range(start, min(start + 24, len(times))):
        k = kind if not hours else code(hourly["weather_code"][i], bool(is_day[i]), winds[i])[0]
        hours.append({"t": "Now" if not hours else hour_label(times[i]), "k": k,
                      "v": temp if not hours else round(hourly["temperature_2m"][i])})
    rain_now = (hourly.get("precipitation_probability") or [None] * len(times))[start]
    daily = data["daily"]
    days = []
    first = next((i for i, d in enumerate(daily["time"]) if dt.date.fromisoformat(d) >= now.date()), 0)
    for i in range(first, min(first + 5, len(daily["time"]))):
        d = daily["time"][i]
        k, _ = code(daily["weather_code"][i], True, (daily.get("wind_speed_10m_max") or [None] * 9)[i])
        name = "Today" if dt.date.fromisoformat(d) == now.date() else dt.date.fromisoformat(d).strftime("%a")
        days.append({"d": name, "k": k, "lo": round(daily["temperature_2m_min"][i]),
                     "hi": round(daily["temperature_2m_max"][i])})
    hi, lo = days[0]["hi"], days[0]["lo"]
    # the keychain's Glance card (owner, 19 Dec): now, today's high and low, the next 3 days.
    # The hours and the later days still go to Claude below, not to the card.
    card = {"city": city, "temp": temp, "cond": cond, "kind": kind, "hi": hi, "lo": lo,
            "daily": days[:3]}
    text = f"{temp}°, {cond}"
    if rain_now is not None and rain_now >= 30 and kind in DRY | {"wind", "fog"}:
        text += f", {rain_now}% rain"
    home_kind = HOME_KIND.get(kind, kind)
    if (rain_now or 0) >= 60 and home_kind not in ("storm", "snow"):
        home_kind = "rain"
    next_hours = ", ".join(f"{hours[j]['t']} {hours[j]['v']}° {code_words(hourly, start + j)}"
                           for j in range(1, min(len(hours), 13), 3))
    week = "; ".join(f"{d['d']} {d['lo']}-{d['hi']}° {code(daily['weather_code'][first + i])[1].lower()}"
                     for i, d in enumerate(days))
    claude = (f"{city}: now {temp}°F and {cond.lower()}, today high {hi}° low {lo}°. "
              f"Coming hours: {next_hours}. Next days: {week}.")
    # what Puffs says out loud as the card appears, without asking Claude (owner, 19 Dec:
    # the voice came 4-11 s after the card, waiting on Claude and then the voice)
    say = f"It's {temp} and {cond.lower()} in {city.split(',')[0].strip()}" if city else f"It's {temp} and {cond.lower()}"
    say += f", with a high of {hi} and a low of {lo}."
    return {"card": card, "kind": home_kind, "text": text[:44],
            "spoken": f"{text}, high {hi}, low {lo}", "claude": claude, "say": say}


def code_words(hourly: dict, i: int) -> str:
    try:
        return code(hourly["weather_code"][i])[1].lower()
    except IndexError:
        return ""


# "weather in <town>, <state>" / "forecast for Paris": the place named in a
# weather question (owner, 11 Dec 7:38: it showed home's card for another town)
PLACE = re.compile(r"\b(?:in|for|at|near)\s+((?:[A-Z][\w'.-]*)(?:[ ,]+(?:[A-Z][\w'.-]*))*)")
NOT_PLACES = {"the", "today", "tomorrow", "tonight", "monday", "tuesday", "wednesday", "thursday", "friday",
              "saturday", "sunday", "december", "january", "the morning", "the afternoon", "the evening"}


def place_in(question: str) -> tuple[str, str] | None:
    """(town, region or "") named in a question, or None."""
    m = PLACE.search(question or "")
    if not m:
        return None
    parts = [p.strip(" .?!") for p in re.split(r",", m.group(1)) if p.strip(" .?!")]
    if not parts or parts[0].lower() in NOT_PLACES:
        return None
    words = parts[0].split()
    town, region = parts[0], parts[1] if len(parts) > 1 else ""
    if not region and len(words) > 1 and words[-1].lower() not in ("city", "falls", "springs", "beach"):
        # "<town> <state>" said without a comma: try the last word as the region
        town, region = " ".join(words[:-1]), words[-1]
    return town, region


def geocode(town: str, region: str = "", timeout: float = 6) -> dict | None:
    """A location like location()'s, from Open-Meteo's geocoding: the best match,
    preferring one whose state or country matches the region."""
    def search(name):
        q = urllib.parse.urlencode({"name": name, "count": 10, "language": "en", "format": "json"})
        req = urllib.request.Request(f"{GEOCODE}?{q}", headers={"User-Agent": "puffs-bridge"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.load(r).get("results") or []
    def pick(found, region):
        r = region.lower()
        if not r:
            return found[0] if found else None
        return next((x for x in found if r in (str(x.get("admin1", "")).lower(), str(x.get("country", "")).lower(),
                                               str(x.get("country_code", "")).lower())), None)
    best = pick(search(town), region)
    if not best and region:   # "New York" said without a comma: the whole phrase is the town
        best = pick(search(f"{town} {region}"), "")
    return _loc(best) if best else None


def _loc(x: dict) -> dict:
    return {"city": str(x.get("name", "")), "lat": round(float(x["latitude"]), 2),
            "lon": round(float(x["longitude"]), 2), "timezone": str(x.get("timezone") or "auto")}


def fetch_raw(timeout: float = 10, loc: dict | None = None) -> tuple[dict, dict] | None:
    """(Open-Meteo's JSON, the location), or None without a location file.
    loc: another place (geocode()); default the home location."""
    loc = loc or location()
    if not loc:
        return None
    q = urllib.parse.urlencode({
        "latitude": f"{loc['lat']:.2f}", "longitude": f"{loc['lon']:.2f}",
        "current": "temperature_2m,weather_code,is_day,wind_speed_10m",
        "hourly": "temperature_2m,weather_code,precipitation_probability,is_day,wind_speed_10m",
        "daily": "temperature_2m_max,temperature_2m_min,weather_code,wind_speed_10m_max",
        "temperature_unit": "fahrenheit", "wind_speed_unit": "mph", "timezone": loc["timezone"], "forecast_days": 6,
    })
    req = urllib.request.Request(f"{ENDPOINT}?{q}", headers={"User-Agent": "puffs-bridge"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.load(r), loc


def fetch(timeout: float = 10) -> dict | None:
    got = fetch_raw(timeout)
    if not got:
        return None
    data, loc = got
    return build(data, loc["city"], local_now(loc["timezone"]))


if __name__ == "__main__":
    w = fetch()
    print(json.dumps(w, indent=1, ensure_ascii=False) if w else "no location file")
