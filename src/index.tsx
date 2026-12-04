import {
    ColorPickerModal,
    DialogButton,
    DropdownItem,
    Focusable,
    PanelSection,
    PanelSectionRow,
    showModal,
    SliderField,
    staticClasses,
    ToggleField,
} from "@decky/ui"
import {definePlugin} from "@decky/api"
import {FC, useEffect, useState, useSyncExternalStore} from "react"
import {FaBraille, FaCog} from "react-icons/fa"
import {backend, DotStyle, hexToHsl, hslaToHex} from "./motionCues"
import {getSnapshot, saveSettings, startMotionCues, subscribe, updateSlider} from "./motionCueStore"

const colorPresets = ["#ffffff", "#00d9ff", "#73ff6b", "#ffcf4a", "#ff4f81"]

const dotStyleOptions: {data: DotStyle; label: string}[] = [
    {data: "transparent", label: "Transparent"},
    {data: "inverted", label: "Inverted"},
]

const GEAR_KEY = "__gear__"

const Content: FC = () => {
    const {gameRunning, settings, confirmed, settingsError} = useSyncExternalStore(subscribe, getSnapshot)
    const [hovered, setHovered] = useState<string | null>(null)
    const [rendererError, setRendererError] = useState<string | null>(null)
    const enabledOnServer = confirmed?.enabled ?? false

    useEffect(() => {
        let mounted = true
        let polling = false
        const refresh = async () => {
            if (polling) return
            polling = true
            try {
                const status = await backend.getStatus()
                if (mounted) setRendererError(status.error)
            } catch (error) {
                console.error("Motion Cue Dots: failed to read renderer status", error)
                if (mounted) setRendererError("Could not read renderer status.")
            } finally {
                polling = false
            }
        }
        void refresh()
        const timer = window.setInterval(refresh, 2000)
        return () => {
            mounted = false
            window.clearInterval(timer)
        }
    }, [enabledOnServer])

    const openColorPicker = () => {
        const {h, s, l} = hexToHsl(settings.dotColor)
        showModal(
            <ColorPickerModal
                closeModal={() => {}}
                title="Dot Color"
                defaultH={h}
                defaultS={s}
                defaultL={l}
                defaultA={1}
                onConfirm={(hsla: string) => saveSettings({dotColor: hslaToHex(hsla)})}
            />
        )
    }

    const swatchSize = "30px"

    // Black ring just inside the edge + white ring around the circumference on hover/focus.
    const ringShadow = (key: string, color: string) =>
        hovered === key
            ? "inset 0 0 0 2px #000000, 0 0 0 3px #ffffff"
            : settings.dotColor.toLowerCase() === color
                ? "0 0 0 2px #ffffff"
                : "inset 0 0 0 1px rgba(255,255,255,0.35)"

    // DialogButton forwards Decky's gamepad focus callbacks reliably; plain DOM
    // onFocus/onBlur are not part of its props and fire inconsistently under
    // gamepad navigation. Use the gamepad callbacks (plus mouse for desktop).
    const clearIfCurrent = (key: string) => setHovered((current) => (current === key ? null : current))
    const hoverHandlers = (key: string) => ({
        onGamepadFocus: () => setHovered(key),
        onGamepadBlur: () => clearIfCurrent(key),
        onMouseEnter: () => setHovered(key),
        onMouseLeave: () => clearIfCurrent(key),
    })

    const isCustomColor = !colorPresets.includes(settings.dotColor.toLowerCase())
    const inverted = settings.dotStyle === "inverted"

    return (
        <PanelSection title="Motion Cue Dots">
            <PanelSectionRow>
                <ToggleField
                    checked={gameRunning && settings.enabled}
                    disabled={!gameRunning}
                    label="Enable"
                    description="Draw motion cue dots over the current game"
                    onChange={(checked) => saveSettings({enabled: checked})}
                />
            </PanelSectionRow>

            {!gameRunning && (
                <PanelSectionRow>
                    <div role="status" style={{color: "#ffc83d", fontSize: "0.9em"}}>
                        Please launch a game before enabling the motion cues
                    </div>
                </PanelSectionRow>
            )}

            {settingsError && (
                <PanelSectionRow>
                    <div role="status" style={{color: "#ffc83d", fontSize: "0.9em"}}>{settingsError}</div>
                </PanelSectionRow>
            )}

            {rendererError && (
                <PanelSectionRow>
                    <div role="status" style={{color: "#ffc83d", fontSize: "0.9em"}}>Renderer problem: {rendererError}</div>
                </PanelSectionRow>
            )}

            <PanelSectionRow>
                <ToggleField
                    checked={settings.simulateMotion}
                    label="Simulate Motion"
                    description="Use a looping car-like motion pattern instead of the Steam Deck's sensors, for testing out your settings :)"
                    onChange={(checked) => saveSettings({simulateMotion: checked})}
                />
            </PanelSectionRow>

            <PanelSectionRow>
                <ToggleField
                    checked={settings.waveMotion}
                    label="Wave Motion"
                    description="Checkerboard dots pulse in size as the field drifts"
                    onChange={(checked) => saveSettings({waveMotion: checked})}
                />
            </PanelSectionRow>

            <PanelSectionRow>
                <DropdownItem
                    label="Dot Style"
                    description={
                        inverted
                            ? "Dots invert the game's colors underneath them, so they stay visible on light and dark scenes"
                            : "Dots are drawn in the chosen color and transparency"
                    }
                    rgOptions={dotStyleOptions}
                    selectedOption={settings.dotStyle}
                    onChange={(option) => saveSettings({dotStyle: option.data as DotStyle})}
                />
            </PanelSectionRow>

            {!inverted && (
            <PanelSectionRow>
                <div style={{display: "flex", flexDirection: "column", gap: "6px", width: "100%"}}>
                    <div style={{fontSize: "0.9em"}}>Dot Color</div>
                    <Focusable style={{display: "flex", alignItems: "center", gap: "10px"}}>
                        {colorPresets.map((color) => (
                            <DialogButton
                                key={color}
                                aria-label={`Dot color ${color}`}
                                aria-pressed={settings.dotColor.toLowerCase() === color}
                                onClick={() => saveSettings({dotColor: color})}
                                {...hoverHandlers(color)}
                                style={{
                                    minWidth: 0,
                                    width: swatchSize,
                                    height: swatchSize,
                                    padding: 0,
                                    border: "none",
                                    borderRadius: "50%",
                                    background: color,
                                    boxShadow: ringShadow(color, color),
                                }}
                            />
                        ))}
                        <DialogButton
                            aria-label="Custom dot color"
                            onClick={openColorPicker}
                            {...hoverHandlers(GEAR_KEY)}
                            style={{
                                minWidth: 0,
                                width: swatchSize,
                                height: swatchSize,
                                padding: 0,
                                marginLeft: "auto",
                                display: "flex",
                                alignItems: "center",
                                justifyContent: "center",
                                border: "none",
                                borderRadius: "50%",
                                background: isCustomColor ? settings.dotColor : "rgba(255,255,255,0.08)",
                                boxShadow:
                                    hovered === GEAR_KEY
                                        ? "inset 0 0 0 2px #000000, 0 0 0 3px #ffffff"
                                        : isCustomColor
                                            ? "0 0 0 2px #ffffff"
                                            : "inset 0 0 0 1px rgba(255,255,255,0.35)",
                            }}
                        >
                            <FaCog/>
                        </DialogButton>
                    </Focusable>
                </div>
            </PanelSectionRow>
            )}

            <PanelSectionRow>
                <SliderField
                    label="Dot Amount"
                    value={settings.dotAmount}
                    min={2}
                    max={24}
                    step={1}
                    showValue
                    notchTicksVisible
                    onChange={(value) => updateSlider({dotAmount: Math.round(value)})}
                />
            </PanelSectionRow>

            <PanelSectionRow>
                <SliderField
                    label="Dot Size"
                    value={settings.dotSize}
                    min={0.25}
                    max={3}
                    step={0.05}
                    showValue
                    onChange={(value) => updateSlider({dotSize: value})}
                />
            </PanelSectionRow>

            {!inverted && (
                <PanelSectionRow>
                    <SliderField
                        label="Transparency"
                        value={settings.transparency}
                        min={0.05}
                        max={1}
                        step={0.05}
                        showValue
                        onChange={(value) => updateSlider({transparency: value})}
                    />
                </PanelSectionRow>
            )}

            <PanelSectionRow>
                <SliderField
                    label="Motion Response"
                    value={settings.response}
                    min={0.25}
                    max={3}
                    step={0.25}
                    showValue
                    onChange={(value) => updateSlider({response: value})}
                />
            </PanelSectionRow>
        </PanelSection>
    )
}

export default definePlugin(() => {
    const onDismount = startMotionCues()

    return {
        name: "Motion Cue Dots",
        titleView: <div className={staticClasses.Title}>Motion Cues</div>,
        content: <Content/>,
        icon: <FaBraille/>,
        alwaysRender: true,
        onDismount,
    }
})
