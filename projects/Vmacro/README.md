# Vmacro 1.0

Android double-tap zone app. No root required.

- Create and move a circular zone.
- Confirm placement with the check mark at the top center.
- A short tap inside the zone is replaced by two taps at the same coordinates.
- A floating 2x ON/OFF control is available.
- Zone radius can be adjusted in the app.
- The accessibility service has canRetrieveWindowContent=false and the project requests no network permissions.

The user must explicitly enable the Vmacro accessibility service. Vmacro uses Android AccessibilityService.dispatchGesture() to issue taps. This MVP captures touches within the small square window that contains the circle; corner and swipe/long-press interactions are replayed as a single gesture.
