// A story overlay ("demooverlay": the Story runs on beneath it, like the
// phone) and a screen of buttons ("demopanel": it pauses the Story, like
// TIPS) whose button runs this extension's Action demo.bump.
let count = 0;
Engine.DefineOverlay("demooverlay");
Engine.on("engine.ready", () => Engine.SetUiData("ext.demo.count", "0"));
Engine.RegisterCommand("demo.overlay", () => Engine.ShowModal("demooverlay"));
Engine.RegisterCommand("demo.overlayClose", () => Engine.CloseModal());
Engine.RegisterCommand("demo.panel", () => Engine.ShowModal("demopanel"));
Engine.RegisterAction("demo.bump", () => {
  count += 1;
  Engine.SetUiData("ext.demo.count", String(count));
});
