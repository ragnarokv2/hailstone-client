-- Package beside the PNGs under <plugin>/ui/<pack>/. Draw from the plugin's own windows.
local names = {
  class = "class", revolver = "revolver", long_barrel = "long_barrel", sawed_off = "sawed_off",
  bullet = "bullet", fan_the_hammer = "fan_the_hammer", dead_eye = "dead_eye",
  loaded_to_the_gills = "loaded_to_the_gills", ricochet = "ricochet",
}
return function(key, size)
  local name = names[key]
  local image = name and hs.UI.assets.InterfaceImage("icons/gs_pack_" .. name .. ".png")
  if not image then return false end
  ui.Image(image, size, size)
  return true
end
