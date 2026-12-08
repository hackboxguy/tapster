# Narration

One block per scene: `## <scene id>`, then the spoken text. The id matches `data-id` of the
scene in `template.html`. Write numbers and symbols the way they should be spoken.

## hook
Every time you tap this touchscreen, the software finds out thirty four milliseconds later. I measured that with a toy screen clicker, and one small hack. Here is how.

## intro
So what is this toy? It's an automatic screen clicker. It costs a few dollars, clips onto your phone, and taps the screen for you, again and again, like a finger that never gets tired. People buy them for tapping games, for sending likes on live streams, and for any boring tap they would rather not do themselves.

## no-brain
Here is the interesting part. Its little tip makes a real capacitive touch, exactly like your finger. But the gadget has no brain. It just taps at its own rhythm. A computer can't tell it when to tap, and it never tells anyone when it did.

## inside
So let's open one up. Inside is one small circuit board, with a two digit display, two buttons, a USB C socket and a single small chip. A pair of thin wires runs up the arm to the touch tip.

## hack
And here is the trick. That chip drives the tip through one tiny resistor. Take that resistor away, connect a wire of our own, and now a USB dongle decides when the tip touches the glass.

## solder
On the real board it looks like this. Remove the one kilo ohm resistor, then solder a pulse wire, power, ground, and two wires for the buttons. If the front pad is too fiddly, there is a second spot on the back.

## wiring
This is the whole circuit. A small microcontroller board on USB, a level converter that translates between three point three and five volts, and six thin wires into the clicker.

## close-up
The other end of the wires goes to the level converter and the dongle. Close the clicker again, and the wires leave through a small opening in the cover.

## result
And this is the finished thing. A modified clicker, a wire harness, and a tiny USB dongle. We call it tapster. A finger that software can control.

## digital-click
So what did we gain? A tap is now a command. We call it a digital click. It is exactly forty milliseconds long, it happens exactly when the software wants it, and it is time stamped to the microsecond. A human finger is never the same twice, and it gets tired. This one doesn't.

## one-shot
The simplest way to use it is the one shot tap. The computer says tap. The dongle sends one pulse. And the tip presses whatever it is clipped on. The phone needs no cable and no special app. It simply thinks a finger touched it.

## tap-train
One command can also fire a whole train of taps. You choose how many, how fast, and how long each one lasts. Here, eight taps, one every four hundred milliseconds, each forty milliseconds long. Watch them travel down the wire, one after the other. And the dongle keeps that rhythm exactly, for eight taps or for eighty thousand.

## who
Who needs a robot finger? Anyone who builds or tests a product with a touchscreen. Test engineers, who tap through the same screens on every software build. Display and driver developers, who hear, it feels laggy, and need a number. Buyers comparing two panel suppliers. And anyone running endurance tests for hours with nobody in the room.

## journey
Now, why does timing matter? Let's follow a single touch through the system. The command goes out, the dongle fires the pulse, and the tip lands on the glass. Then, nothing seems to happen. The touch controller is busy scanning the panel, and that takes about twenty seven milliseconds. Only then does it raise an interrupt. The driver reads the touch report over I squared C, which costs another seven milliseconds. After that, the Linux kernel and the application need just a fraction of a millisecond.

## closed-loop
To measure that delay, we close the loop. The clicker now taps the display of the very same computer that sent the command. So that one computer sees both ends. The tap going out, and the touch event coming back.

## real-setup
Here is that loop on a real lab bench. One Raspberry Pi drives the display, receives its touch events, and commands the clicker through the dongle.

## one-clock
The measurement itself is simple. The dongle records the exact microsecond the tip goes down. Linux records when the touch event arrives. Same computer, same clock. Subtract one from the other, and you have the touch latency. No high speed camera, and no robot arm.

## histogram
So we tapped five hundred times. The result? Between thirty and thirty nine milliseconds, with a median of thirty four. And look at the shape. It is not a bell curve, it is a flat band. That is because the touch chip scans the screen like a bus that leaves every eight milliseconds. How long you wait depends on when you arrive at the stop.

## stages
Where do those thirty four milliseconds go? About twenty seven are spent inside the touch controller. Seven more go to reading the report over I squared C. And Linux and the application together? Zero point one six milliseconds. That thin green line. Ninety nine percent of the delay happens before the operating system even knows about the touch.

## compare
Then we clipped the same clicker onto a cheap HDMI touch monitor. It reports a touch slightly faster, thirty one milliseconds. But it takes almost three times as long to notice that the finger is gone. You would never see that by eye. With a digital click, it is just a number.

## outro
Want to build one? You need a screen clicker, an RP 2040 Zero board, a level converter and some thin wire. The hardware and the software are open. You will find the links below. Thanks for watching.
