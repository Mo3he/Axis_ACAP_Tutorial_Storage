# Third-party notices

The lesson packages (`.eap`) contain only code from this repository. They link at run time against libraries that are part of AXIS OS (GLib, GIO, libcurl, axparameter, axstorage), which are not distributed here.

## Used to build the lessons

| Component | License | Use |
| --- | --- | --- |
| [AXIS ACAP Native SDK](https://github.com/AxisCommunications/acap-native-sdk) container image | Axis license terms | Compiler, libraries and `acap-build`, downloaded at build time |

## Used to build the website (development only, not distributed)

| Component | License |
| --- | --- |
| [marked](https://github.com/markedjs/marked) | MIT |
| [Playwright](https://github.com/microsoft/playwright) | Apache-2.0 |
| [sharp](https://github.com/lovell/sharp) | Apache-2.0 |

## References

The lesson code was written for this tutorial. The use of axstorage follows the [ACAP Native SDK `axstorage` example](https://github.com/AxisCommunications/acap-native-sdk-examples/tree/main/axstorage), and the VAPIX calls from inside the app follow the [`vapix` example](https://github.com/AxisCommunications/acap-native-sdk-examples/tree/main/vapix) (both Apache-2.0) and Axis's [VAPIX access for ACAP applications](https://developer.axis.com/acap/how-to-guides/VAPIX-access-for-ACAP-applications/); the requests follow the [Edge storage API](https://developer.axis.com/vapix/network-video/edge-storage-api/).
