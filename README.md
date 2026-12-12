# More Demons

A [Geode](https://geode-sdk.org) mod for Geometry Dash (Windows and Android64) that adds four extra demon difficulties:

- **Simple Demon**: Easy Demons that are Tier 1 on the GDDL
- **Chaotic Demon**: Extreme Demons in the AREDL top 300
- **Supreme Demon**: Extreme Demons in the AREDL top 250
- **Ultimate Demon**: Extreme Demons in the AREDL top 150

## Building

Every push builds the mod with GitHub Actions for Windows and Android64. Download the `.geode` file from the **Build Output** artifact of the workflow run, then put it in your Geode `mods` folder.

To build locally, install the [Geode SDK and CLI](https://docs.geode-sdk.org/getting-started/) and run:

```sh
geode build
```

## Custom difficulties

In the mod settings, press **Edit** next to *Custom Difficulties* to add difficulties that use a GDDL tier range or an AREDL placement range, with your own PNG icons. The built-in difficulties can also use your own icons.

## Data sources

- AREDL: `https://api.aredl.net/v2/api/aredl/levels`
- GDDL: `https://gdladder.com/api/levels/<id>` (the tier is the rounded `Rating`)
