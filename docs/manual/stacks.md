# Stacks

A **Stack** is a device that holds several chains side by side, its **Layers**. The sound goes through all of them at once and is mixed after. Use one to play two Instruments with the same notes, to split a keyboard, or to blend an effect with the sound without it.

![An Instrument Stack with two Layers](pictures/stack.png)

## Make a Stack

- Of what is there: click a device's card, Shift+click another to select all from the one to the other, and click **Stack these**. They become a Stack with one Layer, and the sound stays the same.
- Of nothing: choose **Effect Stack** from **+ Effect...**, or **Instrument Stack** from the Instrument's **Choose...**.

A Stack from the menu opens at once, with one empty Layer. Otherwise click **Open** on the Stack's card. The path at the top then says where you are, and **Out** leads back. **+ Layer** adds a Layer. Click **Show** on a Layer to see its chain and to add devices to it. A Layer can hold another Stack.

A new Layer of an Effect Stack is empty and lets the sound through, which is how you mix the dry sound in. In an Instrument Stack each Layer has an Instrument of its own.

Each Layer has a volume, a pan, **M** for mute, **S** for solo and a meter. The button **...** has the rest: duplicate, copy, move, colour and remove. To turn a Stack with one Layer back into plain devices, click **Unstack**.

## Which Layer plays which notes

Every Layer of an Instrument Stack has zones. The button **Zone** goes from one to the next:

| | |
| --- | --- |
| **Keys** | The notes it plays |
| **Velocity** | How hard they must be played |
| **Selector** | See below |

Drag the ends over the keyboard or the ruler, or type **Lowest** and **Highest**. A note goes to every Layer whose zones it is in.

For a split keyboard, set one Layer's **Highest** to B2 and the other's **Lowest** to C3. **Fade in** and **Fade out** make the notes near an end softer, so that one Layer passes into the next.

## The Layer Selector

Every Stack has a **Layer Selector**, a number from 0 to 127, and every Layer a zone on it. A Layer plays while the number is in its zone. Click **Spread zones** to give each an equal part.

You can then move from Layer to Layer with one control, or let an LFO or a step sequencer do it. Notes that sound are not cut off, and an effect rings out.

## Macros

A **Macro** is a control of the Stack that moves as many others as you like.

1. Open the Stack. Its Macros are in the list at the left of the modulation panel.
2. Click **Map** beside one, then the button on the control it should move. The Macro takes the name of the control.
3. Do the same for more controls. On the right, the minimum and maximum say how far each one goes.

Click a Macro in the list for its value, its name and its colour. **Set default** makes the value it has the one it goes back to. **+ Macro** in the path adds one, up to 16.

The Macros of the first Stack on a track are also in its strip in the mixer, once they move something. An LFO can move a Macro like any other control.

## Modulators

An LFO, an envelope or another Modulator can belong to a Stack, and then goes where the Stack goes, into its presets as well. Select one, and choose the Stack under **Move to**.
