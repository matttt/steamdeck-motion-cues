import {Router, type Unregisterable} from "@decky/ui"
import {backend, defaultSettings, type MotionCueSettings} from "./motionCues"

type SettingsPatch = Partial<MotionCueSettings>

interface Snapshot {
    gameRunning: boolean
    settings: MotionCueSettings
    confirmed: MotionCueSettings | null
    settingsError: string | null
}

let snapshot: Snapshot = {gameRunning: false, settings: defaultSettings, confirmed: null, settingsError: null}
const listeners = new Set<() => void>()

export const getSnapshot = () => snapshot
export const subscribe = (listener: () => void) => {
    listeners.add(listener)
    return () => { listeners.delete(listener) }
}

function publish(change: Partial<Snapshot>) {
    snapshot = {...snapshot, ...change}
    listeners.forEach(listener => listener())
}

let editVersion = 0
let pending: SettingsPatch | null = null
let sliders: SettingsPatch | null = null
let sliderTimer: number | undefined
let saving = false

async function loadSettings() {
    const version = editVersion
    try {
        const settings = await backend.getSettings()
        if (version === editVersion && !saving && !pending && !sliders)
            publish({confirmed: settings, settings})
    } catch (error) {
        console.error("Motion Cue Dots: failed to load settings", error)
        if (version === editVersion && !snapshot.settingsError)
            publish({settingsError: "Could not load settings."})
    }
}

async function flushWrites() {
    if (saving || !pending) return
    saving = true
    while (pending) {
        const patch = pending
        pending = null
        try {
            const confirmed = await backend.saveSettings(patch)
            publish({confirmed, settings: pending || sliders ? snapshot.settings : confirmed})
        } catch (error) {
            console.error("Motion Cue Dots: failed to save settings", error)
            // Roll back the failed batch but keep edits made while it was saving.
            publish({
                settings: Object.assign({}, snapshot.confirmed ?? defaultSettings, pending, sliders),
                settingsError: "Could not save settings.",
            })
        }
    }
    saving = false
    // A first save can fail before the startup read establishes a rollback value.
    if (!snapshot.confirmed && !sliders) void loadSettings()
}

function applyEdit(patch: SettingsPatch) {
    editVersion++
    publish({settings: {...snapshot.settings, ...patch}, settingsError: null})
}

function flushSliders() {
    window.clearTimeout(sliderTimer)
    sliderTimer = undefined
    if (!sliders) return
    pending = {...pending, ...sliders}
    sliders = null
    void flushWrites()
}

export function updateSlider(patch: SettingsPatch) {
    sliders = {...sliders, ...patch}
    applyEdit(patch)
    window.clearTimeout(sliderTimer)
    sliderTimer = window.setTimeout(flushSliders, 300)
}

export function saveSettings(patch: SettingsPatch) {
    if (patch.enabled && !refreshGameRunning()) return
    pending = {...pending, ...patch}
    applyEdit(patch)
    void flushWrites()
}

let lastGameReport = 0

function reportGameRunning(running: boolean) {
    void backend.setGameRunning(running).catch(error => console.error("Motion Cue Dots: failed to report game state", error))
}

function refreshGameRunning(force = false) {
    const running = Router?.MainRunningApp !== undefined || (Router?.RunningApps?.length ?? 0) > 0
    const changed = running !== snapshot.gameRunning
    if (changed) publish({gameRunning: running})
    if (changed || force || Date.now() - lastGameReport >= 10_000) {
        lastGameReport = Date.now()
        reportGameRunning(running)
    }
    return running
}

export function startMotionCues() {
    void loadSettings()
    refreshGameRunning(true)
    const timer = window.setInterval(() => refreshGameRunning(), 1000)
    let subscription: Unregisterable | undefined
    try {
        subscription = window.SteamClient?.GameSessions?.RegisterForAppLifetimeNotifications?.(() => refreshGameRunning())
    } catch (error) {
        console.warn("Motion Cue Dots: game notifications unavailable", error)
    }
    return () => {
        window.clearInterval(timer)
        subscription?.unregister()
        flushSliders()
        reportGameRunning(false)
    }
}
