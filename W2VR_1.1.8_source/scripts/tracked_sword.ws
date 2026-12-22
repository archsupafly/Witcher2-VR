	timer function W2VRTrackedSword( timeDelta : float )
	{
		var enabled, weaponState, swing, score, best, commit : float;
		var weaponId, gloveId : SItemUniqueId;
		var gloveModel : int;
		var enemies : array< CActor >;
		var target, hitTarget : CActor;
		var pos : Vector;
		var i : int;

		if( !theGame.ReadConfigParamFloat("W2VR", "Blade", "Active", enabled) || enabled < 0.5 )
			return;

		weaponState = 0.0;
		if( IsAlive() && !IsNotGeralt() )
		{
			weaponId = GetCurrentWeapon(CH_Right);
			if( weaponId != GetInvalidUniqueId() )
				weaponState = (float)W2VRAssetId(GetInventory().GetItemName(weaponId));
		}
		gloveId = GetInventory().GetItemByCategory('gloves', true, false);
		if( gloveId != GetInvalidUniqueId() )
			gloveModel = W2VRAssetId(GetInventory().GetItemName(gloveId));
		theGame.WriteConfigParamFloat("W2VR", "Blade", "Gloves", (float)gloveModel);
		theGame.WriteConfigParamFloat("W2VR", "Blade", "Drawn", weaponState);
		if( weaponState < 0.5 ||
			!theGame.ReadConfigParamFloat("W2VR", "Blade", "Swing", swing) || swing < 0.5 )
			return;

		best = 100.0;
		enemies = FindEnemiesInCombatArea();
		for( i = 0; i < enemies.Size(); i += 1 )
		{
			target = enemies[i];
			if( !target || target == this || !target.IsAlive() )
				continue;

			pos = target.GetWorldPosition();
			theGame.WriteConfigParamFloat("W2VR", "Blade", "TargetX", pos.X);
			theGame.WriteConfigParamFloat("W2VR", "Blade", "TargetY", pos.Y);
			theGame.WriteConfigParamFloat("W2VR", "Blade", "TargetZ", pos.Z);
			if( theGame.ReadConfigParamFloat("W2VR", "Blade", "Contact", score) && score >= 0.0 && score < best )
			{
				best = score;
				hitTarget = target;
			}
		}

		if( hitTarget && hitTarget.IsAlive() && theGame.ReadConfigParamFloat("W2VR", "Blade", "Commit", commit) && commit > 0.5 )
		{
			hitTarget.SetLastAttackedByPlayer(true);
			hitTarget.Hit(this, 'Attack');
		}
	}
