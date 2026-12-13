# Playing with Friends

Ezz BOIII has its own friends system. You don't need a VPN or port forwarding to
play together.

- [1. Find your friend code](#1-find-your-friend-code)
- [2. Add a friend](#2-add-a-friend)
- [3. Accept a request](#3-accept-a-request)
- [4. Open your party](#4-open-your-party)
- [5. Join your friend](#5-join-your-friend)
- [6. Invite a friend](#6-invite-a-friend)
- [Troubleshooting](#troubleshooting)

---

## 1. Find your friend code

Open the launcher and go to **Friends**. Your friend code is in the **Your
profile** box. Use the copy button and send it to your friend.

![Friends page](images/launcher-friends.jpg)

Your friend code comes from the `.key` files in `%LOCALAPPDATA%\boiii\user`.
Back that folder up if you reinstall Windows, or your friend code changes.

## 2. Add a friend

In **Add friend**, enter your friend's code or their player name and press
**Send request**.

- **Friend code** always works, even if your friend is offline.
- **Player name** only works while that player has the launcher or the game
  open.

Your request shows up under **Friend requests** until they answer. You can
cancel it from there.

### Recent players

The **Recent** tab lists the people you played with lately. Press **Add friend**
next to someone to send them a request. If they already sent you one, you get an
**Accept** button instead.

![Recent players](images/launcher-recent-players.jpg)

## 3. Accept a request

Incoming requests show up in two places. Accepting in either one works.

**In the launcher**, under **Friend requests**:

![Friend requests in the launcher](images/launcher-friend-requests.jpg)

**In the game**, open **Social** and go to the **Requests** tab:

![Requests tab](images/ingame-social-requests.jpg)

Select the player to open **Player Details**, then choose **Accept Friend
Request** or **Decline Friend Request**.

![Player details](images/ingame-player-details.jpg)

Once it's accepted, you're in each other's friends list. Removing a friend
removes you from their list too.

A friend shows as **Online** when they have the launcher or the game open, and
as **In a joinable game** when their party is open.

## 4. Open your party

Friends can only join you once your party is open. Only the party leader can
open it.

You can open it from the main menu, from a lobby or in the middle of a game:

- **Main menu:** open **Social > Manage Party** and select **Party is closed**
  to switch it to **Party is open**.
- **Lobby:** the same **Party is closed** button is in the lobby menu.
- **In game:** the button is in the pause menu.

|              Social > Manage Party              |                    Lobby                     |
| :---------------------------------------------: | :------------------------------------------: |
| ![Manage party](images/ingame-manage-party.jpg) | ![Lobby menu](images/ingame-lobby-party.jpg) |

Close it again the same way when you don't want anyone else to join.

## 5. Join your friend

You can join while your friend is in a lobby or in the middle of a match. If
they're playing on a dedicated server, you connect straight to that server.

If the host is playing a mod or a custom map you don't have, you get a prompt to
download it first. Accept it so you don't end up with missing files.

### From the Social tab

Open **Social > Friends**, select your friend and press **Join** (**J**), or
choose **Join Game** in **Player Details**.

![Social friends](images/ingame-social-friends.jpg)

### From the server browser

Open the **Server Browser** and go to the **Friends** tab. Joinable friends are
listed in green. Select one and press **Join Server**.

![Server browser friends tab](images/ingame-server-browser-friends.jpg)

### From the launcher

When a friend is joinable, a **Join** button shows up next to them on the
**Friends** page. It starts the game and joins them.

### From Discord

If Discord is running, your friends see your game in your Discord profile. While
your party is open (or you're on a server), they can use **Ask to Join** or
**Join** there. The game starts if it isn't already open and joins you. This
works for anyone on your Discord friends list, even if they aren't on your Ezz
BOIII friends list.

### The result

You end up in the same party:

![Friends in the same party](images/ingame-friends-party.jpg)

## 6. Invite a friend

Open **Social > Friends**, select your friend and choose **Invite to Party**. If
your party is closed, inviting opens it.

Your friend gets a notification. In their **Social > Friends** list you show up
as **Invited you to play**, and they can join with **Accept Invite** in **Player
Details**.

> [!NOTE]
>
> If you connected Steam with **Connect Steam** on the launcher home page, you
> can also invite each other and join through Steam.

---

## Troubleshooting

- **"No online player has that name"**: the player isn't online. Use their
  friend code instead.
- **"Couldn't reach the master server"**: check your internet connection and try
  again in a minute. Requests you already sent aren't lost.
- **Your friend shows as offline**: they need the launcher or the game open. It
  can take up to a minute to update.
- **No Join button**: the host hasn't opened their party, or they're in the main
  menu with the party closed. See [Open your party](#4-open-your-party).
- **Can't open the party**: only the party leader can open it.
